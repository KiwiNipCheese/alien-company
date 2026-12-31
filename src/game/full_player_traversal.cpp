// The other player's ladders, mantles and floor vents on its copy (full_player_traversal.h).
#include "game/full_player_traversal.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/private_hiding_graph.h"
#include "game/entity_path.h"
#include "game/character_spawn.h"
#include "game/npc_position_native.h"
#include "game/active_level.h"
#include "game/level_scripts.h"
#include "game/trigger_policy.h"
#include "game/world_animation.h"
#include "game/prompt_mark.h"
#include "game/device_stages.h"
#include "game/scene_relay.h"
#include "game/own_interaction.h"
#include "game/copy_pose.h"
#include "game/copy_hand.h"
#include "game/copy_sight.h"
#include "game/full_player_audio.h"
#include "game/full_player_aim.h"
#include "game/beat_relay.h"
#include "game/spectate_gate.h"
#include "game/device_catalog.h"
#include "game/active_level.h"
#include "core/hooks.h"
#include "core/config.h"
#include "core/twin.h"
#include "core/log.h"
#include <algorithm>
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cstdlib>
#include <iterator>

namespace aimp {
namespace {
namespace fpi = full_player_input;
namespace wa = world_animation;
namespace ds = device_stages;
// The traversal archetypes (CathodeLib dump):
// composite = the instance's definition GUID; branch = the nested instance holding the CMD leaves
// (0: directly inside). The instances are the active level's, generated per level by
// tools/level-manifest (src/game/levels/*.inc Traversals; only where the definition holds every leaf and
// marker below), used in TECH_COMMS and, with [net] level_parity, in every other level (level_scripts.h).
struct Instance { entity_path::Path path; uint32_t composite, branch; };
constexpr uint32_t kLadder = 0x98A16405, kLadderTraversal = 0x8DAE10D1;   // ladder_scalable / traversal (PCA_Looping)
constexpr uint32_t kMantle = 0x0114A436;                                   // Traversal_OneShot_OnSpline
constexpr uint32_t kFloorVent = 0x611975AE;                                // Door_floor_vent_logic
const char* KindName(uint32_t composite) {
    return composite == kLadder ? "ladder" : composite == kMantle ? "mantle" : composite == kFloorVent ? "floor vent" : "traversal";
}
unsigned CatalogCount() {
    if (!level_scripts::Active()) return 0;
    const unsigned n = active_level::Current().traversalCount;
    return n < fpi::kTraversalCatalogSize ? n : fpi::kTraversalCatalogSize;
}
bool CatalogAt(unsigned i, Instance& out) {
    if (i >= CatalogCount()) return false;
    const auto& t = active_level::Current().traversals[i];
    out = {t.path, t.composite, t.composite == kLadder ? kLadderTraversal : 0u};
    return true;
}
// CMD_PlayAnimation leaf -> the PositionMarker its Marker parameter references, and
// that marker's authored yaw inside its composite (degrees).
struct Leaf { uint32_t composite, leaf, marker; float yaw; };
const Leaf kLeaves[] = {
    {kLadder, 0x3D475EB0u, 0x2BDB7708u, 0}, {kLadder, 0xC866C5C1u, 0x4EE877C0u, 0},   // idle_left / idle_right
    {kLadder, 0xC1126A4Bu, 0x79AA944Cu, 0}, {kLadder, 0x9BA9A978u, 0x796883AFu, 0},   // intro_1 (bottom) / intro_2 (top)
    {kLadder, 0x49B55D80u, 0x4EE877C0u, 0}, {kLadder, 0x7B080F53u, 0x2BDB7708u, 0},   // up_right / FORWARDS_LOOP_B_1
    {kLadder, 0xEE7C3C52u, 0x4EE877C0u, 0}, {kLadder, 0x55FE09AEu, 0x2BDB7708u, 0},   // BACKWARDS_LOOP_A_1 / _B_5
    {kLadder, 0xD161AE07u, 0x796883AFu, 0}, {kLadder, 0x28318F13u, 0x796883AFu, 0},   // EXIT_AT_END_ANIM_1/2 (top)
    {kLadder, 0x6D766FECu, 0x79AA944Cu, 0}, {kLadder, 0x853C53C0u, 0x79AA944Cu, 0},   // EXIT_AT_END_ANIM_3/4 (bottom)
    {kMantle, 0x0F4ACC56u, 0xA3EF65A4u, 90},                                           // trav_fp_mantle_up_1m_1
    {kFloorVent, 0x610F176Au, 0x5E74F703u, 0}, {kFloorVent, 0x85A9E025u, 0x5733FBE0u, -90},   // CMD_PlayAnimation_1/2
    {kFloorVent, 0x625F95F8u, 0x2F5221B2u, 180}, {kFloorVent, 0xD2DDDF86u, 0x80A7E0A5u, 90},  // CMD_PlayAnimation_3/4
};
const Leaf* LeafOf(uint32_t composite, uint32_t leaf) {
    for (const auto& l : kLeaves) if (l.composite == composite && l.leaf == leaf) return &l;
    return nullptr;
}
using world_animation::Rests;
uint32_t MarkerOf(uint32_t composite, uint32_t leaf) { const auto* l = LeafOf(composite, leaf); return l ? l->marker : 0; }
constexpr uintptr_t kCommandInterface = 0xE34960;   // CMD_PlayAnimation entity+20 vtable
constexpr uint32_t kAuthoredAction = 0xEADB58;       // body+36C while a scripted command animates the character
constexpr uint32_t kRetryMs = 1500;                 // a cue whose start the copy refuses is retried this long
constexpr uint32_t kAnchorMs = 250;
constexpr uint32_t kSourceRefreshMs = 20000;        // a source keeps its State alive this long after a cue
uint32_t sourceRefreshes = 0;

uintptr_t image = 0;
SRWLOCK lock = SRWLOCK_INIT;
bool Copy(uintptr_t at, void* out, size_t n) {
    if (!at) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Read(uintptr_t at, uint32_t* out) { return at && Copy(at, out, 4); }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Read(at, &v) ? v : 0; }
using Assign = void*(__thiscall*)(void*, const void*);
void Release(uintptr_t& h, bool message = false) {
    if (!h) return; const uintptr_t zero = 0; reinterpret_cast<Assign>(image + (message ? 0xAA130 : 0x673C0))(&h, &zero);
}
uintptr_t Entity(uintptr_t handle) { return handle ? Word(handle + 12) : 0; }
bool Child(uintptr_t parent, uint32_t id, uintptr_t& out) {
    Release(out);
    using Find = uintptr_t*(__thiscall*)(void*, uintptr_t*, const uint32_t*);
    if (!parent || Word(Entity(parent)) != image + 0xFE1D2C) return false;
    reinterpret_cast<Find>(image + 0x561EF0)(reinterpret_cast<void*>(Entity(parent)), &out, &id);
    return out && Entity(out) && Word(Entity(out) + 12) == id && Word(Entity(out) + 8) == parent;
}
// m (3x4, columns = images of the basis, column 3 = position) := m * Ry(yaw), the
// marker's own authored yaw applied in its composite's frame.
void RotateY(float m[12], float degrees) {
    if (!degrees) return;
    const float a = degrees * 3.14159265f / 180.f, c = std::cos(a), s = std::sin(a);
    for (unsigned r = 0; r < 3; ++r) {
        const float x = m[4 * r + 0], z = m[4 * r + 2];
        m[4 * r + 0] = x * c - z * s; m[4 * r + 2] = x * s + z * c;
    }
}
bool Matrix(uintptr_t entity, float out[12]) {
    using M = float*(__thiscall*)(void*, float*);
    __try { reinterpret_cast<M>(image + 0x4C2900)(reinterpret_cast<void*>(entity), out); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// 4B48C0(actor handle*) -> the command processor of the character it names, at one offset in every Character body.
using Processor = uintptr_t(__cdecl*)(void*);
Processor processorOriginal = nullptr; bool processorHook = false;
thread_local uintptr_t redirectTo = 0; thread_local unsigned redirected = 0; thread_local bool startingCopy = false;
uintptr_t __cdecl ProcessorOf(void* handle) {
    const auto own = processorOriginal(handle);
    if (redirectTo && own) { ++redirected; return redirectTo; }
    return own;
}
// --- the time of an authored animation ---------------------------------------
// 256BE0 (thiscall, the update of the authored action EADB58: +4 its body, +14 its animation, +54/+58 the script pair of its
// CMD_PlayAnimation's ExternalTime, +7C its own speed). With a pair it sets the animation's time (vt+54) to that script variable
// (256D81..256DDD) and stops its clock (vt+3C 0); without one the clock runs at +7C. The variable belongs to the device and is
// turned only where its player stands, so on the other machine the copy stood in the first pose of every lever and save terminal. Here the owner's time is read (vt+50) and the copy's is set to it: both fields cleared, the time given.
using ActionUpdate = void(__thiscall*)(void*); ActionUpdate actionOriginal = nullptr; bool actionHook = false;
std::atomic<float> ownTime{-1.f}; std::atomic<uint32_t> ownTimeAt{0};
std::atomic<uintptr_t> driveBody{0}; std::atomic<uint32_t> driveSerial{0}, driveResets{0}, driven{0}; std::atomic<float> drivenTime{-1.f}, drivenOwner{-1.f};
// Where the game anchors the animation: every update writes its Marker's place (pair at the action's +44) to body+F90 as a 4x4
// (256CC6 -> 2894C0, columns first). A ladder's script moves that marker from rung to rung and 4C2900 does not see it, so the
// copy was anchored at its owner's feet, climbed 1.3-2.7 m too low and fell past the top (ladder_hub).
std::atomic<uint32_t> anchorMarker{0}; std::atomic<bool> anchorReady{false}; float anchor[12]{};
// A resting animation hangs on the marker of the step before it, which stands still then: its place counts at any time of the animation. For a step only the
// first 0.3 s count, because until then the script may still move the marker. Without its anchor a rest was played at its owner's root, 1.37 m too low. What the last look at an animation saw is kept for the log.
std::atomic<bool> anchorRest{false}; std::atomic<uint32_t> anchorSeen{0}; std::atomic<float> anchorTime{-1.f};
void ReadAnchor(uintptr_t body, uintptr_t action, float time) {
    const auto want = anchorMarker.load(std::memory_order_acquire);
    if (!want || anchorReady.load()) return;
    anchorSeen = Word(action + 0x44); anchorTime = time;
    if ((time > .3f && !anchorRest.load()) || anchorSeen.load() != want) return;
    float m[16]{}, root[3]{}; if (!Copy(body + 0xF90, m, sizeof(m)) || !Copy(body + 0x70, root, sizeof(root))) return;
    for (const float v : m) if (!std::isfinite(v)) return;
    for (unsigned c = 0; c < 3; ++c) {
        const float n = m[4 * c] * m[4 * c] + m[4 * c + 1] * m[4 * c + 1] + m[4 * c + 2] * m[4 * c + 2];
        if (n < .9f || n > 1.1f || std::fabs(m[12 + c] - root[c]) > 8.f) return;
    }
    for (unsigned r = 0; r < 3; ++r) for (unsigned c = 0; c < 4; ++c) anchor[4 * r + c] = m[4 * c + r];
    anchorReady.store(true, std::memory_order_release);
}
bool AnimationTime(uintptr_t animation, float& out) {
    __try { using Get = float(__thiscall*)(void*); out = reinterpret_cast<Get>(Word(Word(animation) + 0x50))(reinterpret_cast<void*>(animation));
        return std::isfinite(out); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The animation the copy is in, for the whole body it is drawn with (copy_body.h): its command, and its body until that is released.
// The request it was started with names it (its slot in the body is used again by a cupboard, a grab, a scene).
struct Shown { uintptr_t request = 0; uint32_t leaf = 0, grab = 0, pairs[4]{}; }; SRWLOCK shownLock = SRWLOCK_INIT; Shown shown; std::atomic<uintptr_t> shownBody{0};
void Show(uintptr_t body, uintptr_t request, uint32_t leaf, uint32_t grab = 0) {
    Shown s; s.request = request; s.leaf = leaf; s.grab = grab; const bool known = request && Copy(request + 0x34, s.pairs, sizeof(s.pairs));
    AcquireSRWLockExclusive(&shownLock); shown = s; ReleaseSRWLockExclusive(&shownLock); shownBody.store(known ? body : 0, std::memory_order_release);
}
void TellBody(uintptr_t body, uintptr_t action) {
    AcquireSRWLockShared(&shownLock); const auto s = shown; ReleaseSRWLockShared(&shownLock); uint32_t pairs[4]{};
    if (Word(body + 0x3570) != s.request || !Copy(s.request + 0x34, pairs, sizeof(pairs)) || std::memcmp(pairs, s.pairs, sizeof(pairs))) return;
    const auto animation = Word(action + 0x14); float t = -1, length = -1; if (!animation || !AnimationTime(animation, t)) return;
    __try { using Get = float(__thiscall*)(void*); length = reinterpret_cast<Get>(Word(Word(animation) + 0x4C))(reinterpret_cast<void*>(animation)); } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    CopyBodyClip(body, s.leaf, s.grab, t, length, GetTickCount());
}
// A scene of the level plays on the copy (scene_relay.cpp: a press whose scene holds its player): nobody started a command here, and until 0.10.38 the drawn body did not
// know what it was at: stiff legs at the weapon scanner. The request names the scene's own command.
std::atomic<uint32_t> sceneToldAt{0};
void TellScene(uintptr_t body, uintptr_t action) {
    uint32_t pairs[4]{}; const auto request = Word(body + 0x3570); if (!request || !Copy(request + 0x34, pairs, sizeof(pairs))) return;
    const uint32_t leaf = CopyWorkKnows(pairs[0]) ? pairs[0] : CopyWorkKnows(pairs[2]) ? pairs[2] : 0; const auto animation = Word(action + 0x14); float t = -1, length = -1;
    if (!leaf || !animation || !AnimationTime(animation, t)) return;
    __try { using Get = float(__thiscall*)(void*); length = reinterpret_cast<Get>(Word(Word(animation) + 0x4C))(reinterpret_cast<void*>(animation)); } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    static std::atomic<uint32_t> told{0}; if (told.exchange(leaf) != leaf) AIMP_INFO("full-player traversal: a scene plays %08X on the copy: its body knows", leaf);
    CopyBodyClip(body, leaf, 0, t, length, GetTickCount()); sceneToldAt = GetTickCount() | 1;
}
// Never to its end: the game ends an action whose time is within a frame of its length (vt+4C), and its owner's may come back
// from there (a lever let go after the last pull). The copy's ends with its owner's, by the cue.
constexpr float kShortOfEndS = .1f;
bool SetAnimationTime(uintptr_t action, uintptr_t animation, float t) {
    __try { using Get = float(__thiscall*)(void*);
        const float length = reinterpret_cast<Get>(Word(Word(animation) + 0x4C))(reinterpret_cast<void*>(animation));
        if (length > kShortOfEndS && t > length - kShortOfEndS) t = length - kShortOfEndS;
        auto* a = reinterpret_cast<volatile uint32_t*>(action); a[0x54 / 4] = 0; a[0x58 / 4] = 0; *reinterpret_cast<volatile float*>(action + 0x7C) = 0;
        using Set = void(__thiscall*)(void*, float); reinterpret_cast<Set>(Word(Word(animation) + 0x54))(reinterpret_cast<void*>(animation), t); return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void __fastcall UpdateAction(void* self, void*) {
    const auto action = reinterpret_cast<uintptr_t>(self), body = Word(action + 4);
    if (body && body == driveBody.load(std::memory_order_acquire) && Word(action) == image + kAuthoredAction) {
        static wa::Follow follow; static uint32_t serial = 0, resets = 0; static uintptr_t on = 0; static bool taken = false;   // the copy's update: one thread at a time
        const auto want = driveSerial.load(), again = driveResets.load(); const auto animation = Word(action + 0x14);
        if (serial != want || on != action || resets != again) { follow.Reset(); serial = want; on = action; resets = again; taken = false; }
        fpi::Frame frame; bool fresh = false;
        if (animation && FullPlayerRemoteLatestFrame(body, frame, fresh)) {
            const auto now = GetTickCount();
            if (frame.traversal.kind == fpi::TraversalCue::World && frame.traversal.serial == want) follow.Sample(frame.sequence, frame.traversal.time, now);
            if (follow.any) {
                const float t = follow.Show(now); float is = -1; AnimationTime(animation, is);
                // One that plays by its own clock and keeps up is left alone: its sounds hang on that clock.
                if (!taken) taken = Word(action + 0x54) || is < 0 || std::fabs(is - t) > wa::kFollowOwnClockS;
                if (taken && SetAnimationTime(action, animation, t)) ++driven;
                drivenTime = taken ? t : is; drivenOwner = follow.time;
            }
            // Before its owner's first word: this machine's own variable may stand at the end of an earlier use, and the animation
            // was over after three updates (save_terminal).
            else if (Word(action + 0x54) && SetAnimationTime(action, animation, 0)) { taken = true; ++driven; drivenTime = 0; }
        }
    }
    actionOriginal(self);
    if (body && body == shownBody.load(std::memory_order_acquire) && Word(action) == image + kAuthoredAction) TellBody(body, action);
    else if (body && Word(action) == image + kAuthoredAction && FullPlayerCopyOwnsBody(body)) TellScene(body, action);
    if (body && Word(action) == image + kAuthoredAction && body == npc_position_native::NativePlayer(image, Read)) {
        const auto animation = Word(action + 0x14); float t = -1;
        if (animation && AnimationTime(animation, t)) { ownTime = t; ownTimeAt = std::max<uint32_t>(GetTickCount(),1); ReadAnchor(body, action, t); }
    }
}
struct Redirect {
    explicit Redirect(uintptr_t processor) { redirectTo = processor; redirected = 0; startingCopy = true; }
    ~Redirect() { redirectTo = 0; startingCopy = false; }
};
// 130720 initialises a command's authored properties (animation names, marker), 14B210 starts it on the character its
// message names. Until 0.10.5 only the first was called here: a ladder cue was "started" and nothing played.
void Begin(uintptr_t& command, uintptr_t& trigger) {
    using Typed = bool(__thiscall*)(void*, void*, void*);
    const auto iface = reinterpret_cast<void*>(Entity(command) + 0x20);
    reinterpret_cast<Typed>(image + 0x130720)(iface, &command, &trigger);
    reinterpret_cast<Typed>(image + 0x14B210)(iface, &command, &trigger);
}
// The actor a command on the copy names (the copy's own private identity where its level gives it one, else the local player's) and the
// copy's processor, to which the start is always redirected (wa::ProcessorForCopy). nullptr: found; else what was missing.
const char* ActorFor(const FullPlayerNativeContext& c, uintptr_t& actor, uintptr_t& processor) {
    using Resolve = uintptr_t*(__thiscall*)(void*, uintptr_t*, const void*);
    using Body = uintptr_t(__cdecl*)(void*);
    const auto manager = reinterpret_cast<void*>(Word(image + 0x134EF40));
    processor = 0; Release(actor);
    if (!processorHook) return "processor_not_hooked";
    reinterpret_cast<Resolve>(image + 0x5236A0)(manager, &actor, reinterpret_cast<void*>(c.body + 0x54));
    if (actor && reinterpret_cast<Body>(image + 0x4B4810)(&actor) == c.body &&
        (processor = wa::ProcessorForCopy(c.local, 0, c.body, processorOriginal(&actor), Word)) != 0) return nullptr;
    Release(actor);
    reinterpret_cast<Resolve>(image + 0x5236A0)(manager, &actor, reinterpret_cast<void*>(c.local + 0x54));
    if (!actor) return "own_player_unresolved";
    if (reinterpret_cast<Body>(image + 0x4B4810)(&actor) != c.local) { Release(actor); return "own_player_is_another_body"; }
    processor = wa::ProcessorForCopy(c.local, processorOriginal(&actor), c.body, 0, Word);
    if (!processor) { Release(actor); return "copy_has_no_processor"; }
    return nullptr;
}

// A command request on a body, told from a later one in the same inline slot (body+3580/+36D0) by the pairs it was made for (+34).
struct RequestKey {
    uint32_t pairs[4]{};
    void Take(uintptr_t request) { if (!Copy(request + 0x34, pairs, sizeof(pairs))) std::memset(pairs, 0, sizeof(pairs)); }
    bool On(uintptr_t body, uintptr_t request) const {
        uint32_t now[4]{};
        return body && request && (Word(body + 0x3570) == request || Word(body + 0x3574) == request) &&
            Copy(request + 0x34, now, sizeof(now)) && !std::memcmp(now, pairs, sizeof(now));
    }
};

// The one way to start a CMD_PlayAnimation for the partner's copy. The contract: never this machine's own player. `processor` is the copy's
// (ActorFor), and every lookup of a character during the start answers it, whatever player the command carries. A request of that command
// that reached this machine's player all the same is stopped as the game stops one (12C9A0, for this command alone) and false comes back:
// skip the animation. The player's own requests are never touched. CATHODE section held.
struct Stray { uintptr_t body = 0, request = 0; RequestKey key; uint32_t at = 0, count = 0; } stray;
constexpr uint32_t kStrayMs = 5000;
bool BeginOnCopy(const FullPlayerNativeContext& c, uintptr_t processor, uintptr_t& command, uintptr_t& trigger) {
    using Pair = uint32_t*(__thiscall*)(void*, uint32_t*);
    uint32_t pair[2]{}; reinterpret_cast<Pair>(image + 0x4C3360)(reinterpret_cast<void*>(Entity(command)), pair);     // as 14B210 names it in the request
    const auto before = wa::RequestsOf(c.local, Word);
    { Redirect to(processor); Begin(command, trigger); }
    const auto request = wa::Strayed(before, wa::RequestsOf(c.local, Word), pair[0], pair[1]);
    if (!request) return true;
    stray.body = c.local; stray.request = request; stray.key.Take(request); stray.at = GetTickCount();
    using Typed = bool(__thiscall*)(void*, void*, void*);
    reinterpret_cast<Typed>(image + 0x12C9A0)(reinterpret_cast<void*>(Entity(command) + 0x20), &command, &trigger);
    if (++stray.count <= 12 || !(stray.count & 31))
        AIMP_WARN("full-player traversal: the partner's animation %08X:%08X reached this machine's own player; stopped and skipped (%u so far)", pair[0], pair[1], stray.count);
    return false;
}
// One that does not end by that stop is ended as the copy's own are; a request that is another one by now is left alone.
bool RetireRequest(uintptr_t body, uintptr_t request, bool own);
void StrayStep(uintptr_t local) {
    if (!stray.request) return;
    const uint32_t since = GetTickCount() - stray.at;
    if (local != stray.body || since > kStrayMs || !stray.key.On(local, stray.request)) { stray.request = 0; return; }
    if (since >= wa::kStopGraceMs) RetireRequest(local, stray.request, true);
}

// --- source -----------------------------------------------------------------
struct Source {
    fpi::TraversalCue cue{};
    wa::Playing playing;
    uint32_t worldCues = 0, worldEnds = 0, ownedElsewhere = 0;
    uint32_t captures = 0, unmatched = 0, noMarker = 0, markerReads = 0, anchored = 0;
    uint32_t pendingMarker = 0; struct { uint32_t marker = 0, at = 0; uint8_t index = 0; float matrix[12]{}; } lastAnchor;
    uint32_t restsByLast = 0, restAnchors = 0, unanchored = 0;
    fpi::TraversalCue pending{}; bool waiting = false; uint32_t pendingAt = 0;   // a catalogued cue waits for its anchor, kAnchorMs at most
    uint32_t lastLeaf = 0, lastAt = 0;
    uint32_t lastPath[8]{}; unsigned lastCount = 0;
} source;

// --- receiver ---------------------------------------------------------------
enum class Graph : uint8_t { Idle, Ready, Retiring, Retired, Failed };
const char* GraphName(Graph g) {
    switch (g) { case Graph::Idle: return "idle"; case Graph::Ready: return "ready"; case Graph::Retiring: return "retiring";
    case Graph::Retired: return "retired"; default: return "failed"; }
}
struct Receiver {
    private_hiding_graph::Lease lease;
    Graph state = Graph::Idle;
    const char* reason = "idle";
    uint32_t composite = 0, generation = 0;
    uintptr_t copyBody = 0;
    bool released = false;
    // Handles of the command started last (kept until the next start or retirement).
    uintptr_t branch = 0, command = 0, marker = 0, actor = 0, trigger = 0, processor = 0, request = 0;   // request: its own, on the body
    RequestKey key;
    uint32_t stopped = 0, stopAt = 0, forced = 0; bool stopping = false; wa::ClimbEnd end;
    uint16_t applied = 0, pending = 0; uint32_t pendingSince = 0;
    uint32_t created = 0, retired = 0, started = 0, refused = 0, retries = 0, dropped = 0, outputsDropped = 0;
    uint32_t lastLeaf = 0, lastIndex = 0, lastStartedAt = 0, actionVt = 0;
    float lastPos[3]{}, lastMatrix[12]{}; uint32_t ownRests = 0; bool restNext = false;      // ownRests: begun by the copy itself after a step (wa::RestAfter); not after one that was stopped
    const char* lastRefusal = "";
    const char* lastPendingWhy = nullptr; uint32_t pendingLeaf = 0; uint32_t overtaken = 0;   // why the pending cue has not started yet; cues lost to the next one
} receiver;
std::atomic<bool> receiverSpawned{false};
// The level's own command, started on the copy.
struct World {
    uintptr_t command = 0, actor = 0, trigger = 0, processor = 0, body = 0, request = 0; RequestKey key;
    uint32_t leaf = 0, parent = 0, startedAt = 0, stopAt = 0, generation = 0; bool ending = false, stopSent = false, replaced = false;   // replaced: its owner has gone on to the next one
    uint32_t started = 0, stopped = 0, finished = 0, refused = 0, outputsDropped = 0, actionSeenAt = 0, seen = 0, forced = 0;
    const char* lastRefusal = "";
} world; wa::BeginAgain beginAgain;
// The Zone of the partner's animation, asked for here (world_animation.h kSceneZones).
struct ZoneAsked { uint32_t leaf = 0, parent = 0, at = 0, seen = 0, generation = 0, asked = 0, letGo = 0; uint16_t serial = 0; const char* last = "idle"; } zoneAsked;       // under `lock`
// The running one after this machine's own player started the same command. Posts come from any thread: a lock of its own, nothing is
// called under it.
SRWLOCK takenLock = SRWLOCK_INIT; wa::TakenCommand taken; std::atomic<uintptr_t> takenRequest{0};
std::atomic<uintptr_t> joining{0};     // the copy's body while it joins a command this machine's own player is on (world_animation.h PlaysForBoth)
// Entities whose outputs are the copy's animation, not this level's script: while it plays and a little longer, unless
// this machine's own player starts the same one. Written under `lock`, read in the output hook.
constexpr uint32_t kLateOutputMs = 5000;
struct Muted { std::atomic<uintptr_t> entity{0}; std::atomic<uint32_t> until{0}; };   // until 0: as long as it plays
Muted muted[16];
void Mute(uintptr_t entity) {
    Muted* slot = &muted[0];
    for (auto& m : muted) { if (m.entity == entity) { slot = &m; break; } if (!m.entity || (m.until && int32_t(GetTickCount() - m.until) > 0)) slot = &m; }
    slot->until = 0; slot->entity = entity;
}
void Unmute(uintptr_t entity, bool now, uint32_t lateMs = kLateOutputMs) {
    for (auto& m : muted) if (m.entity == entity) { if (now) m.entity = 0; else m.until = (GetTickCount() + lateMs) | 1; }
}
bool IsMuted(uintptr_t entity) {
    for (auto& m : muted) if (m.entity.load(std::memory_order_relaxed) == entity) { const auto u = m.until.load(std::memory_order_relaxed);
        return !u || int32_t(GetTickCount() - u) <= 0; }
    return false;
}

// --- the device's tool in the copy's hand (world_animation.h PropDevice) ------
// The device instance's attachment node is asked to attach (and later detach) through its own pins, queued as a link of the
// level would (BeatRelayCallPin), and its prop is shown and hidden through its own. While a pin is on its way, that instance's
// VariableThePlayer answers the copy (FullPlayerTraversalPropPlayer, asked by every VariableThePlayer provider). Every output of
// the node and of the prop is dropped on this machine: "card accepted", "stop the camera", the keypad's next step are the
// other player's, not this game's.
struct Prop {
    wa::PropHold hold;
    uintptr_t node = 0, character = 0, prop = 0, body = 0;   // entities (+C their leaf), the copy's body
    std::atomic<uintptr_t> answering{0}; std::atomic<uintptr_t> answerBody{0}; std::atomic<uint32_t> answerUntil{0};
    // A node, and its tool, asked to detach for this machine's player: the "detached" ends the answer, and neither word reaches the script (Return).
    std::atomic<uintptr_t> returned{0}, returnedProp{0}; std::atomic<uint32_t> returnedUntil{0}, returnedDropped{0};
    uint32_t attaches = 0, detaches = 0, refused = 0, answers = 0; const char* last = "idle";
    uint32_t path[64]{}; unsigned depth = 0;     // the device's instance, for a prompt that lies outside it (device_stages.h OwnUse)
    wa::PropTail tail; std::atomic<uintptr_t> asked{0}, tailProp{0}; uint32_t tailsCut = 0;      // asked: the node the answer is for
    bool waits = false;                          // it lies where it is until the hand has it (PropDevice::inAt)
    uint32_t gone[2]{};                          // an item the partner took from its place and that went with it: seen again when this machine's player takes it
} prop;
ds::OwnUse ownUse; uint32_t ownTakes = 0, ownKept = 0;     // under `lock`
int partsLever = 1;                              // twin only, twin-animate:parts0|1: the films "today" and "new" in one game
// The device's own sounds for the partner's use of it (device_stages.h Sound). Started here for the copy only; on its user's own machine
// the device's script plays them. Nothing waits for them: one that cannot start is left out.
struct Sounds { ds::Playing playing; uint32_t started = 0, stopped = 0, refused = 0, kept = 0; const char* last = "idle"; } sounds;   // under `lock`
uintptr_t EntityOf(void* manager, uint32_t leaf, uint32_t parent) {
    using Resolve = uintptr_t*(__thiscall*)(void*, uintptr_t*, const void*);
    const uint32_t pair[2] = {leaf, parent}; uintptr_t handle = 0;
    reinterpret_cast<Resolve>(image + 0x5236A0)(manager, &handle, pair);
    const auto entity = handle ? Word(handle + 0xC) : 0; Release(handle);
    return entity && Word(entity + 0xC) == leaf ? entity : 0;
}
void SoundStart(void* manager, uint32_t leaf, uint32_t parent) {
    if (!leaf || !parent) return;
    const auto entity = EntityOf(manager, leaf, parent);
    if (!entity) { ++sounds.refused; sounds.last = "sound_not_loaded"; return; }
    if (!sounds.playing.Start(leaf, parent, ownUse)) { ++sounds.kept; sounds.last = "own_player_uses_it"; return; }
    FullPlayerAudioWatch(entity);
    if (const char* why = BeatRelayCallPin(manager, leaf, parent, ds::kPinPlay)) { sounds.playing = {}; ++sounds.refused; sounds.last = why; return; }
    sounds.last = "started";
    if (++sounds.started <= 12) AIMP_INFO("full-player traversal: the device's own sound %08X:%08X starts for the partner's use", leaf, parent);
}
// The use of that device was cut short: the sound it started last ends with it.
void SoundCut(void* manager, uint32_t parent) {
    const auto leaf = sounds.playing.Cut(parent); if (!leaf) return;
    if (!BeatRelayCallPin(manager, leaf, parent, ds::kPinSilence)) { ++sounds.stopped; sounds.last = "cut_short"; }
}
void PropAnswer(uintptr_t body) {
    prop.answerBody = body; prop.answerUntil = (GetTickCount() + wa::kPropAnswerMs) | 1; prop.asked = prop.node; prop.answering = prop.character;
}
void PropDetach(void* manager, const char* why) {
    if (!prop.hold.device) return;
    if (prop.waits) { prop.waits = false; prop.last = why; prop.hold.Clear(); prop.node = prop.character = prop.prop = 0; return; }      // the hand never had it
    const auto* d = prop.hold.device; const auto parent = prop.hold.parent;
    if (prop.hold.in) SoundCut(manager, parent);        // it never came out by itself (PropEnded)
    if (prop.body && FullPlayerCopyOwnsBody(prop.body)) PropAnswer(prop.body);
    const char* a = BeatRelayCallPin(manager, d->node, parent, wa::kPinDetach);
    const char* b = BeatRelayCallPin(manager, d->prop, parent, wa::kPinHide);
    // Short: a player here who takes the device next waits for the node's own "attached" (the jack's first stage hangs on it).
    Unmute(prop.node, false, wa::kPropAnswerMs); Unmute(prop.prop, false, wa::kPropAnswerMs);
    ++prop.detaches; prop.last = a ? a : b ? b : why;
    if (prop.detaches <= 12) AIMP_INFO("full-player traversal: %s's prop leaves the copy (%s)", d->name, a ? a : b ? b : why);
    if (d->inAt > 0) { prop.gone[0] = d->prop; prop.gone[1] = parent; }
    prop.tail.Begin(prop.node, prop.prop, parent, GetTickCount()); prop.tailProp = prop.prop;
    prop.hold.Clear(); prop.node = prop.character = prop.prop = 0;
}
// The hand has it now.
void PropTake(void* manager) {
    const auto* d = prop.hold.device; const auto parent = prop.hold.parent; prop.waits = false;
    Mute(prop.node); Mute(prop.prop); PropAnswer(prop.body);
    const char* a = BeatRelayCallPin(manager, d->node, parent, wa::kPinAttach);
    const char* b = BeatRelayCallPin(manager, d->prop, parent, wa::kPinShow);
    if (a) { ++prop.refused; prop.last = a; PropDetach(manager, a); return; }
    ++prop.attaches; prop.last = b ? b : "attached"; SoundStart(manager, prop.hold.SoundIn(), parent);
    if (prop.attaches <= 12) AIMP_INFO("full-player traversal: %s's prop goes to the copy's hand (instance %08X)", d->name, parent);
}
// Before the partner's animation is begun: true while its Zone has only just been asked for.
bool ZoneWaits(void* manager, const fpi::TraversalCue& cue, uint32_t generation) {
    const auto leaf = partsLever ? wa::ZoneOf(cue.leaf) : 0; if (!leaf) return false;
    auto& z = zoneAsked; const auto now = GetTickCount();
    if (z.leaf == leaf && z.parent == cue.parent && z.generation == generation) { z.serial = cue.serial; z.seen = now; return now - z.at < wa::kZoneWaitMs; }
    const auto entity = EntityOf(manager, leaf, cue.parent); if (!entity) { z.last = "not_there"; return false; }
    Mute(entity); Unmute(entity, false, wa::kZoneQuietMs);
    if (wa::ZoneUnloads(leaf)) BeatRelayCallPin(manager, leaf, cue.parent, wa::kPinZoneKeep);
    if (const char* why = BeatRelayCallPin(manager, leaf, cue.parent, wa::kPinZoneLoad)) { z.last = why; return false; }
    const auto asked = z.asked + 1, letGo = z.letGo; z = {leaf, cue.parent, now, now, generation, asked, letGo, cue.serial, "asked_for"};
    if (asked <= 12) AIMP_INFO("full-player traversal: the zone %08X:%08X of the partner's animation %08X is asked for here", leaf, cue.parent, cue.leaf);
    return true;
}
// `playing`: its owner is still in it.
void ZoneStep(void* manager, uint32_t generation, bool playing) {
    auto& z = zoneAsked; if (!z.leaf) return; const auto now = GetTickCount();
    if (generation != z.generation) { z.leaf = 0; z.last = "another_world"; return; }
    if (playing) { z.seen = now; return; }
    if (now - z.seen < wa::kZoneOverMs) return;
    if (const auto entity = EntityOf(manager, z.leaf, z.parent)) { Mute(entity); Unmute(entity, false, 1500); if (wa::ZoneUnloads(z.leaf)) BeatRelayCallPin(manager, z.leaf, z.parent, wa::kPinZoneUnload); BeatRelayCallPin(manager, z.leaf, z.parent, wa::kPinZoneLetGo); }
    ++z.letGo; z.last = "let_go"; z.leaf = 0;
}
// The copy's animation of device `d`, instance `parent`, started (nullptr: one that brings no tool).
// `at`, `depth`: that instance's path, nullptr when it is another than the animation's.
void PropBegin(void* manager, const wa::PropDevice* d, uint32_t parent, uintptr_t body, const uint32_t* at, unsigned depth) {
    if (!Config::Get().remoteProps) return;
    if (d && !partsLever && d->inAt > 0) d = nullptr;
    if (prop.hold.device && !prop.hold.Holds(d, parent)) PropDetach(manager, "another device");
    if (!d) return;
    // One panel, two players: the tool is one entity, and it stays with the player of this machine from its press to its last animation. The
    // partner's was taken out of its hand again and again (door 7:49-57), and with it the "detached" that draws its weapon.
    const bool plays = source.playing.active && source.cue.kind == fpi::TraversalCue::World && source.cue.parent == parent;
    if (ownUse.Uses(parent) || ownUse.Covers(at, depth) || plays) { ++ownKept; prop.last = "own_player_uses_it"; return; }
    if (prop.hold.Holds(d, parent)) { prop.hold.Next(); SoundStart(manager, prop.hold.SoundIn(), parent); return; }
    const auto node = EntityOf(manager, d->node, parent), character = EntityOf(manager, d->character, parent), shown = EntityOf(manager, d->prop, parent);
    if (!node || !character || !shown) { ++prop.refused; prop.last = "device_entities_not_loaded"; return; }
    prop.hold.Begin(d, parent); prop.node = node; prop.character = character; prop.prop = shown; prop.body = body;
    prop.depth = at && depth <= std::size(prop.path) ? depth : 0; if (prop.depth) std::memcpy(prop.path, at, 4 * prop.depth);
    if ((prop.waits = d->inAt > 0)) { prop.last = "lies_there_yet"; return; }
    PropTake(manager);
}
// The owner's animation is over: the tool stays in the hand for kPropEndMs, its way out is heard now.
bool StageDone(uint32_t parent);      // below: the device of that instance was worked to its end
void PropEnded(void* manager) {
    prop.hold.Ended(GetTickCount(), StageDone(prop.hold.parent)); SoundStart(manager, prop.hold.SoundOut(), prop.hold.parent);
}
// time: where the owner's animation of that device stands, < 0: it plays none.
void PropStep(void* manager, bool copy, uintptr_t body, float time) {
    if (!prop.hold.device) return;
    if (!copy || body != prop.body) { PropDetach(manager, "the copy is gone"); return; }
    if (prop.waits && !prop.hold.endAt && time >= prop.hold.device->inAt) PropTake(manager);
    else if (!prop.waits && prop.hold.device->outAt > 0 && time >= prop.hold.device->outAt) PropDetach(manager, "its owner let go of it");
    else if (prop.hold.Due(GetTickCount())) PropDetach(manager, "its animation is over");
    else if (copy_hand::ToolGoes(Config::Get().remoteHand, prop.hold.endAt, FullPlayerEquipmentOwnerDrawnAt())) PropDetach(manager, "its owner draws something else");
}

// --- the device's own moving parts (device_stages.h) --------------------------
struct Stages {
    ds::Hold hold; ds::Pulls pulls; wa::Follow follow; const ds::Lights* lights = nullptr;
    uint32_t path[64]{}; unsigned depth = 0; uint32_t pullsOf = 0;
    uint32_t time[2]{}, part[2]{}, generator = 0;      // script pairs: its External_time, its animation; the generator's instance
    uintptr_t body = 0, partEntity = 0, lastPart = 0; uint32_t lastParent = 0;      // last: the part that is still muted for a moment
    uint32_t begins = 0, completed = 0, rests = 0, commits = 0, lit = 0, refused = 0, writes = 0; float shown = -1, seen = -1; const char* last = "idle";
    // this machine's own player at a device: the same two pairs, for the comparison (twin status) and so that its own use wins
    uint32_t ownParent = 0, ownPart[2]{}; float ownSeen = -1;
} stages;
// A VariableFloat's value (+20). Its reader takes [value interface +0C], the entity's +20 (21DC10, 1A1860).
bool WriteFloat(void* manager, const uint32_t pair[2], float value) {
    const auto entity = EntityOf(manager, pair[0], pair[1]);
    if (!entity || Word(entity) != image + 0xDE3D60) return false;
    __try { *reinterpret_cast<volatile float*>(entity + 0x20) = value; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Where a PlayEnvironmentAnimation (vtable DF1628) stands: its controller (+E0), the animation it plays (+D4), the time (+8). -1: nowhere.
float PartTime(void* manager, const uint32_t pair[2]) {
    const auto entity = pair[0] ? EntityOf(manager, pair[0], pair[1]) : 0; float t = -1;
    if (!entity || Word(entity) != image + 0xDF1628) return -1;
    const auto controller = Word(entity + 0xE0); if (!controller || !(Word(controller + 0x120) & 1)) return -1;
    const auto playing = Word(controller + 0xD4 + ((Word(controller + 0x11C) >> 8) & 1) * 4);
    return playing && Copy(playing + 8, &t, sizeof(t)) ? t : -1;
}
bool SetPartTime(void* manager, const uint32_t pair[2], float t) {
    if (PartTime(manager, pair) < 0) return false;
    const auto controller = Word(EntityOf(manager, pair[0], pair[1]) + 0xE0), playing = Word(controller + 0xD4 + ((Word(controller + 0x11C) >> 8) & 1) * 4);
    __try { *reinterpret_cast<volatile float*>(playing + 8) = t; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void StagePin(void* manager, uint32_t leaf, uint32_t parent, uint32_t pin) {
    if (const char* why = BeatRelayCallPin(manager, leaf, parent, pin)) { ++stages.refused; stages.last = why; }
}
// Whose instance holds the sounds of the running stage: a crank's are the generator's.
uint32_t StageSoundParent() { return stages.hold.stage == ds::Stage::Crank ? stages.generator : stages.hold.parent; }
bool StageDone(uint32_t parent) {
    const auto& h = stages.hold; return h.device && parent && h.parent == parent && h.stage != ds::Stage::Intro && ds::EndOf(h.stage, *h.device, h.last) == ds::End::Complete;
}
void StageForget(const char* why) {
    sounds.playing.Forget(StageSoundParent());
    if (stages.partEntity) Unmute(stages.partEntity, true);
    stages.hold = {}; stages.partEntity = 0; stages.last = why;
}
void StageFinish(void* manager, bool loaded) {
    if (!stages.hold.device) return;
    const auto& d = *stages.hold.device; const auto stage = stages.hold.stage; const float last = stages.hold.last;
    const auto end = ds::EndOf(stage, d, last);
    if (loaded && stage != ds::Stage::Intro) {
        const bool crank = stage == ds::Stage::Crank;
        WriteFloat(manager, stages.time, end == ds::End::Complete ? crank ? ds::kCrankFinal : d.final : d.start);
        // A pull that ran to its end stops the part by itself, as in retail; the crank's has no such end.
        if (d.stops && (end == ds::End::Rest || crank)) StagePin(manager, stages.part[0], stages.part[1], ds::kPinStop);
        if (end == ds::End::Complete && crank) stages.pullsOf = 0;
    }
    ++(end == ds::End::Complete ? stages.completed : stages.rests);
    if (end != ds::End::Complete) SoundCut(manager, StageSoundParent()); else sounds.playing.Forget(StageSoundParent());      // it rings out
    if (stages.begins <= 12) AIMP_INFO("full-player traversal: %s %08X: its parts %s (the last time was %.2f s, %u pulls)", d.name, stages.hold.parent,
        end == ds::End::Complete ? "ran to their end" : stage == ds::Stage::Intro ? "stay where the first stage left them" : "go back to rest", last, stages.pulls.count);
    if (stages.partEntity) { Unmute(stages.partEntity, false, ds::kLatePartMs); stages.lastPart = stages.partEntity; stages.lastParent = stages.hold.parent; }
    stages.hold = {}; stages.partEntity = 0; stages.last = end == ds::End::Complete ? "complete" : "rest";
}
// A box the partner's use opens for good (device_stages.h Opening). It is state, not a show: done also when the copy could not play that
// animation, and never undone.
struct Openings {
    uint32_t part[2]{}, opened[2]{}, own[2]{}, ownOpened[2]{}; uint32_t started = 0, already = 0, ownOpens = 0, switched = 0, refused = 0, heard = 0; const char* last = "idle";
    float seen = -1, ownSeen = -1; int isOpen = -1, ownIsOpen = -1;            // twin status
} openings;       // under `lock`
std::atomic<uint64_t> openedHere{0};       // the last one the partner opened: read by the beat relay, which must not take `lock`
// A 2D recording of the partner's animation, on its copy, only close by ([spawn] locker_sound_m).
void HearNear(uint32_t event, uintptr_t body) {
    float at[3]{}, here[3]{}; const auto local = npc_position_native::NativePlayer(image, Read);
    if (!event || !body || !local || !Copy(body + 0x70, at, sizeof(at)) || !Copy(local + 0x70, here, sizeof(here))) return;
    const float d = std::sqrt((at[0] - here[0]) * (at[0] - here[0]) + (at[1] - here[1]) * (at[1] - here[1]) + (at[2] - here[2]) * (at[2] - here[2]));
    if (d <= Config::Get().lockerSoundM && FullPlayerAudioPostOnCopy(event, false, true)) ++openings.heard;
}
void OpeningBegin(void* manager, uint32_t leaf, uint32_t in, uintptr_t body) {
    const auto* o = ds::OpeningOf(leaf); if (!o || !Config::Get().remoteStages) return;
    const auto command = EntityOf(manager, leaf, in); entity_path::Path path;
    if (!command || !entity_path::Capture(command, Read, path) || path.count < 2) { ++openings.refused; openings.last = "device_not_loaded"; return; }
    const auto depth = path.count - 1;
    if (!ds::PairAt(path.ids.data(), depth, o->inside, o->part, openings.part) || !ds::PairAt(path.ids.data(), depth, 0, o->opened, openings.opened)) { ++openings.refused; openings.last = "no_path"; return; }
    const auto parent = openings.opened[1], part = EntityOf(manager, openings.part[0], openings.part[1]);
    if (!part || Word(part) != image + 0xDF1628) { ++openings.refused; openings.last = "parts_not_loaded"; return; }
    const bool own = ownUse.Uses(parent) || ownUse.Covers(path.ids.data(), depth) || (source.playing.active && source.cue.kind == fpi::TraversalCue::World && source.cue.parent == parent);
    uint8_t is = 0; const auto opened = EntityOf(manager, openings.opened[0], parent); if (!opened || !Copy(opened + 0x20, &is, 1)) is = 0;
    const auto what = ds::OpenHere(is != 0, PartTime(manager, openings.part), own);
    if (what == ds::Open::Own) { ++openings.ownOpens; openings.last = "own_player_uses_it"; return; }
    if (what == ds::Open::Already) openedHere = uint64_t(openings.part[0]) << 32 | openings.part[1];
    if (what == ds::Open::Start) {
        Mute(part); Unmute(part, false, ds::kOpeningMs);
        if (const char* why = BeatRelayCallPin(manager, openings.part[0], openings.part[1], ds::kPinStart)) { Unmute(part, true); ++openings.refused; openings.last = why; return; }
        openedHere = uint64_t(openings.part[0]) << 32 | openings.part[1];
        openings.last = "opens"; HearNear(o->heard, body);
        if (++openings.started <= 12) AIMP_INFO("full-player traversal: %s %08X opens here with the partner's use", o->name, parent);
    } else { ++openings.already; openings.last = "open_already"; }
    // At once, not at the animation's end: this machine's own player finds it open from here on and goes straight to it.
    if (opened && !is) {
        if (const char* why = BeatRelayCallPin(manager, openings.opened[0], parent, ds::kPinSetTrue)) { ++openings.refused; openings.last = why; } else ++openings.switched; }
}
// The parts that go with one animation (device_stages.h CueParts). The end pins are resolved at the start: the cue names its end only.
struct Parts {
    const ds::CueParts* row = nullptr; uint32_t ends[ds::kCueEnds][3]{}, time[2]{}; uint32_t path[64]{}; unsigned depth = 0; uint32_t parent = 0; uintptr_t body = 0;
    wa::Follow follow; uint32_t begins = 0, over = 0, own = 0, done = 0, refused = 0; const char* last = "idle"; const char* lastName = "";
    uint32_t step[2]{}, since = 0, stepped = 0;                // the part kept in step (CueParts::step), since when, how often it was set
} cueParts;       // under `lock`
struct LaterPin { uint32_t leaf, parent, pin, due; uint16_t quietMs; bool ofParts; } laterPins[16]{}; unsigned laterCount = 0;       // what comes after the animation began (PinAt::at); under `lock`
ds::Raised raised;
std::atomic<uint32_t> sceneStartLeaf{0}, sceneStartUntil{0};
const char* PartPin(void* manager, uint32_t leaf, uint32_t parent, uint32_t pin, uint16_t quietMs) {
    if (quietMs) if (const auto e = EntityOf(manager, leaf, parent)) { Mute(e); Unmute(e, false, quietMs); }
    const char* why = BeatRelayCallPin(manager, leaf, parent, pin); if (!why && pin == ds::kPinPlay) raised.Add(leaf, parent); return why;
}
void PartsLater(void* manager) {
    const auto now = GetTickCount();
    for (unsigned i = 0; i < laterCount;) { const auto p = laterPins[i]; if (int32_t(now - p.due) < 0) { ++i; continue; }
        laterPins[i] = laterPins[--laterCount]; if (const char* why = PartPin(manager, p.leaf, p.parent, p.pin, p.quietMs)) { ++cueParts.refused; cueParts.last = why; } }
}
void PartsEnd(void* manager) {
    if (!cueParts.row) return;
    // Let go before its time: what was still to come does not come (0.3 s: the last one of a scene that ran to its end).
    const auto now = GetTickCount(); for (unsigned i = 0; i < laterCount;) if (laterPins[i].ofParts && int32_t(laterPins[i].due - now) > 300) laterPins[i] = laterPins[--laterCount]; else ++i;
    for (const auto& e : cueParts.ends) if (e[0]) if (const char* why = BeatRelayCallPin(manager, e[0], e[1], e[2])) { ++cueParts.refused; cueParts.last = why; }
    std::memset(cueParts.ends, 0, sizeof(cueParts.ends)); cueParts.time[0] = 0; cueParts.step[0] = 0; cueParts.row = nullptr; ++cueParts.over;
}
void PartsBegin(void* manager, const entity_path::Path& path, uintptr_t body) {
    const auto* ids = path.ids.data(); const auto* c = ds::PartsOf(ids, path.count);
    if (c && c == cueParts.row && body == cueParts.body && beginAgain.tries && beginAgain.serial == uint16_t(receiver.applied) && path.count - 1 == cueParts.depth && !std::memcmp(cueParts.path, ids, 4 * cueParts.depth)) return;      // the same use, begun again: its parts go on
    PartsEnd(manager); if (!c || (partsLever == 0 && c->since)) return;
    const auto depth = path.count - 1; uint32_t pair[2]{}; cueParts.lastName = c->name;
    if (!ds::PairAt(ids, depth, 0, c->command, pair)) { ++cueParts.refused; cueParts.last = "no_path"; return; }
    const auto parent = pair[1];
    if (ownUse.Uses(parent) || ownUse.Covers(ids, depth) || (source.playing.active && source.cue.kind == fpi::TraversalCue::World && source.cue.parent == parent)) { ++cueParts.own; cueParts.last = "own_player_uses_it"; return; }
    if (c->done) { uint8_t is = 0; const auto e = depth > c->doneUp && ds::PairAt(ids, depth - c->doneUp, 0, c->done, pair) ? EntityOf(manager, pair[0], pair[1]) : 0;
        if (e && Copy(e + 0x20, &is, 1) && is) { ++cueParts.done; cueParts.last = "done_already"; return; } }
    unsigned run = 0;
    const auto at = [&](const ds::PinAt& p) { return p.leaf && depth > p.up && ds::PairAt(ids, depth - p.up, p.inside, p.leaf, pair); };
    if (c->time && ds::PairAt(ids, depth, 0, c->time, cueParts.time)) { cueParts.follow.Reset(); WriteFloat(manager, cueParts.time, 0); }
    for (const auto& p : c->begin) if (at(p)) {
        if (p.at > 0) { if (laterCount < std::size(laterPins)) { laterPins[laterCount++] = {pair[0], pair[1], p.pin, uint32_t(GetTickCount() + p.at * 1000), p.quietMs, true}; ++run; } }
        else if (const char* why = PartPin(manager, pair[0], pair[1], p.pin, p.quietMs)) { ++cueParts.refused; cueParts.last = why; } else ++run; }
    for (unsigned i = 0; i < ds::kCueEnds; ++i) if (at(c->end[i])) { cueParts.ends[i][0] = pair[0]; cueParts.ends[i][1] = pair[1]; cueParts.ends[i][2] = c->end[i].pin; }
    cueParts.since = GetTickCount(); cueParts.stepped = 0; if (!c->step || !ds::PairAt(ids, depth, 0, c->step, cueParts.step)) cueParts.step[0] = 0;
    cueParts.row = c; cueParts.parent = parent; cueParts.body = body; cueParts.depth = depth <= std::size(cueParts.path) ? depth : 0; std::memcpy(cueParts.path, ids, 4 * cueParts.depth); if (run) cueParts.last = "started";
    if (++cueParts.begins <= 12) AIMP_INFO("full-player traversal: %s %08X: %u of its parts go with the copy's %08X", c->name, parent, run, c->command);
}
// Whoever started it, the part stands where the copy's animation stands. One the relay did not start (its press counts once) begins with the hand.
void PartInStep(void* manager) {
    const auto now = GetTickCount(), at = now - cueParts.since; if (!world.command || at < 120 || cueParts.stepped >= 6) return;
    const float hand = drivenTime.load(), part = PartTime(manager, cueParts.step); if (hand < 0) return;
    if (part < 0) { if (at > 350 && at < 900 && !cueParts.stepped && !BeatRelayCallPin(manager, cueParts.step[0], cueParts.step[1], ds::kPinStart)) ++cueParts.stepped; return; }
    if (std::fabs(part - hand) > 0.07f && SetPartTime(manager, cueParts.step, hand) && ++cueParts.stepped <= 6) AIMP_INFO("full-player traversal: %s: its part stood at %.2f s, the hand at %.2f s: set to it", cueParts.lastName, part, hand);
}
void PartsStep(void* manager, bool copy, uintptr_t body, bool sample, uint32_t sequence, float time) {
    if (laterCount) PartsLater(manager);
    if (!cueParts.row) return;
    if (!copy || body != cueParts.body) { PartsEnd(manager); return; }
    if (cueParts.step[0]) PartInStep(manager);
    if (!cueParts.time[0]) return;
    const auto now = GetTickCount(); if (sample) cueParts.follow.Sample(sequence, time, now);
    if (cueParts.follow.any) WriteFloat(manager, cueParts.time, cueParts.follow.Show(now));
}
// What the partner's animation does to its device, whether or not the copy could play it.
void DeviceBegin(void* manager, uint32_t leaf, uint32_t in, uintptr_t body) {
    OpeningBegin(manager, leaf, in, body);
    if (!Config::Get().remoteStages) return;
    HearNear(ds::HeardOf(leaf), body);
    entity_path::Path path; const auto command = EntityOf(manager, leaf, in);
    if (command && entity_path::Capture(command, Read, path)) PartsBegin(manager, path, body); else PartsEnd(manager);
}
// The copy's animation at `path` started. Returns the tool this device puts in its user's hand, and that device's instance.
const wa::PropDevice* StageBegin(void* manager, const entity_path::Path& path, uintptr_t body, uint32_t& toolParent) {
    const auto m = ds::Find(path.ids.data(), path.count); uint32_t pair[2]{};
    if (!m.device || !ds::PairAt(path.ids.data(), m.depth, 0, m.device->part, pair)) { if (stages.hold.device) StageFinish(manager, true); return nullptr; }
    const auto parent = pair[1]; const auto& d = *m.device;
    const auto* tool = wa::PropOfNode(d.propNode); toolParent = parent;
    if (!Config::Get().remoteStages) return tool;
    if (stages.hold.device && !stages.hold.On(&d, parent)) StageFinish(manager, true);
    stages.depth = m.depth <= std::size(stages.path) ? m.depth : 0; std::memcpy(stages.path, path.ids.data(), 4 * stages.depth);
    if (ownUse.Uses(parent) || ownUse.Covers(stages.path, stages.depth) || (source.playing.active && stages.ownParent == parent)) { stages.last = "own_player_uses_it"; ++stages.refused; return tool; }
    if (!ds::PairAt(path.ids.data(), m.depth, d.grab, ds::kExternalTime, stages.time) ||
        !ds::PairAt(path.ids.data(), m.depth, d.inside, m.stage == ds::Stage::Intro ? d.introPart : d.part, stages.part)) { ++stages.refused; stages.last = "no_path"; return tool; }
    if (m.stage == ds::Stage::Quit) { stages.hold.Begin(&d, parent, m.stage); StageFinish(manager, true); return tool; }
    const auto part = EntityOf(manager, stages.part[0], stages.part[1]);
    if (!part || Word(part) != image + 0xDF1628) { ++stages.refused; stages.last = "parts_not_loaded"; return tool; }
    if (stages.partEntity && stages.partEntity != part) Unmute(stages.partEntity, false, ds::kLatePartMs);
    stages.hold.Begin(&d, parent, m.stage); stages.follow.Reset(); stages.body = body; stages.partEntity = part; ++stages.begins; stages.last = "started";
    stages.lights = nullptr;
    if (m.stage == ds::Stage::Crank) {
        uint32_t g[2]{}; const auto depth = m.depth;
        if (depth >= 2 && ds::PairAt(path.ids.data(), depth - 1, 0, 1, g)) { stages.lights = ds::LightsOf(path.ids[depth - 1]); stages.generator = g[1]; }
        if (stages.pullsOf != parent) { stages.pulls = {}; stages.pullsOf = parent; }
        stages.pulls.armed = true;
    }
    Mute(part);          // the fuse box's asks this machine's player for the tool
    while (const auto leaf = stages.hold.SoundDue()) SoundStart(manager, leaf, parent);
    if (!stages.hold.prepared) { stages.hold.prepared = true; for (const auto p : d.prepare) if (p) StagePin(manager, p, parent, ds::kPinTrigger); }
    if (stages.hold.Timed()) { stages.shown = d.start; if (!WriteFloat(manager, stages.time, d.start)) { ++stages.refused; stages.last = "no_time_variable"; } }
    StagePin(manager, stages.part[0], stages.part[1], ds::kPinStart);
    if (stages.begins <= 12) AIMP_INFO("full-player traversal: %s %08X: its parts move with the copy (stage %u, animation %08X:%08X)", d.name, parent,
        unsigned(m.stage), stages.part[0], stages.part[1]);
    return tool;
}
// Twin only (twin-animate:watch:<LEAF>:<PARENT>,...): where parts of a device stand on this machine, whoever started them: a PlayEnvironmentAnimation's time,
// a VariableFloat's value, a switch or a VariableBool as 0/1; -1: it does not play, -2: it is not loaded.
struct Watched { uint32_t pair[10][2]{}; float seen[10]{}; unsigned count = 0; } watched;      // under `lock`
// Twin only (twin-animate:look:<LEAF>:<PARENT>[:<CHILD>]): an entity's first words to the log, and those of an entity inside its composite. The same object on two machines, drawn on
// one and not on the other, differs there.
struct LookAt { uint32_t leaf = 0, parent = 0, child = 0; } lookAt;      // under `lock`
void LookStep(void* manager) {
    if (!lookAt.leaf) return;
    const auto say = [&](const char* what, uint32_t leaf, uint32_t parent) {
        const auto e = EntityOf(manager, leaf, parent); if (!e) { AIMP_INFO("look: %s %08X:%08X is not there", what, leaf, parent); return; }
        uint32_t w[64]{}; char text[64 * 9 + 1]{}; unsigned n = 0; for (; n < 64 && Copy(e + 4 * n, w + n, 4); ++n) std::snprintf(text + 9 * n, 10, "%08X ", w[n]);
        AIMP_INFO("look: %s %08X:%08X vt %06X: %s", what, leaf, parent, unsigned(w[0] - image), text); };
    say("entity", lookAt.leaf, lookAt.parent); entity_path::Path path; uint32_t pair[2]{};
    if (const auto e = lookAt.child ? EntityOf(manager, lookAt.leaf, lookAt.parent) : 0; e && entity_path::Capture(e, Read, path) && path.count > 1 && ds::PairAt(path.ids.data(), path.count - 1, lookAt.leaf, lookAt.child, pair)) say("inside", pair[0], pair[1]);
    lookAt.leaf = 0;
}
void WatchStep(void* manager) {
    LookStep(manager);
    for (unsigned i = 0; i < watched.count; ++i) {
        const auto e = EntityOf(manager, watched.pair[i][0], watched.pair[i][1]); float& v = watched.seen[i]; v = -2; if (!e) continue;
        const auto vt = Word(e) - image; uint8_t is = 0; if (vt == 0xDF1628) v = PartTime(manager, watched.pair[i]); else if (vt == 0xDE3D60) { if (!Copy(e + 0x20, &v, 4)) v = -2; } else v = Copy(e + 0x20, &is, 1) ? float(is) : -2; }
}
void StageStep(void* manager, bool copy, uintptr_t body, bool sample, uint32_t sequence, float time) {
    if (twin::Active()) { WatchStep(manager); stages.ownSeen = PartTime(manager, stages.ownPart); openings.seen = PartTime(manager, openings.part); openings.ownSeen = PartTime(manager, openings.own);
        const auto open = [&](const uint32_t p[2]) { uint8_t v = 0; const auto e = p[0] ? EntityOf(manager, p[0], p[1]) : 0; return e && Copy(e + 0x20, &v, 1) ? int(v) : -1; };
        openings.isOpen = open(openings.opened); openings.ownIsOpen = open(openings.ownOpened); }
    if (!stages.hold.device) return;
    if (!copy || body != stages.body) { StageFinish(manager, true); return; }
    const auto now = GetTickCount();
    if (stages.hold.endAt) if (const float t = ds::RunOn(*stages.hold.device, stages.hold.stage, stages.hold.last, now - stages.hold.endAt); t >= 0) {
        if (t > stages.shown) stages.shown = t;
        WriteFloat(manager, stages.time, stages.shown); if (twin::Active()) stages.seen = PartTime(manager, stages.part); return;
    }
    if (stages.hold.Due(now)) { StageFinish(manager, true); return; }
    if (twin::Active()) stages.seen = PartTime(manager, stages.part);
    if (!stages.hold.Timed() || stages.hold.endAt) return;
    if (sample) { stages.follow.Sample(sequence, time, now); if (time >= 0) stages.hold.last = time; }
    if (!stages.follow.any) return;
    stages.shown = stages.follow.Show(now);
    if (WriteFloat(manager, stages.time, stages.shown)) ++stages.writes;
    while (const auto leaf = stages.hold.SoundDue()) SoundStart(manager, leaf, stages.hold.parent);
    if (stages.hold.Commit()) { ++stages.commits; if (stages.hold.device->committed) StagePin(manager, stages.hold.device->committed, stages.hold.parent, ds::kPinTrigger); }
    if (stages.hold.stage == ds::Stage::Crank && time >= 0 && stages.pulls.Step(time) && stages.lights) {
        ++stages.lit; StagePin(manager, stages.lights->light[stages.pulls.count - 1], stages.generator, ds::kPinLightOn);
        SoundStart(manager, stages.lights->sound[stages.pulls.count - 1], stages.generator); }
}

// The request at `request` is the body's current command and did not end after its stop: ended as the engine ends one.
bool RetireRequest(uintptr_t body, uintptr_t request, bool own) {
    if (!own && twin::Active() && Config::Get().debugCopyAnimationHang) return false;   // the test's comparison run
    if (!body || !request || Word(body + 0x3570) != request || (Word(request) != image + 0xEB1788 && !wa::ScriptDeath(Word(request + 0x34)) && !wa::ScriptDeath(Word(request + 0x3C)))) return false;
    const uint32_t ended = wa::kRequestEnded;
    __try { *reinterpret_cast<volatile uint32_t*>(request + 0x2C) = ended; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void ReleaseCommand() {
    receiver.stopping = false; if (receiver.command) shownBody.store(0, std::memory_order_release);
    Release(receiver.trigger, true); Release(receiver.actor); Release(receiver.command); Release(receiver.marker); Release(receiver.branch);
}
void RetireStep() {
    if (!receiver.released) {
        ReleaseCommand();
        if (receiver.lease.attempted && !private_hiding_graph::PrepareRetirement(receiver.lease, image, receiver.generation)) {
            receiver.state = Graph::Failed; receiver.reason = private_hiding_graph::Read(receiver.lease).reason; receiverSpawned = false; return;
        }
        receiver.released = true;
    }
    const auto result = private_hiding_graph::Retire(receiver.lease, image, receiver.generation);
    if (result == private_hiding_graph::Retirement::Refused) {
        receiver.state = Graph::Failed; receiver.reason = private_hiding_graph::Read(receiver.lease).reason; receiverSpawned = false; return;
    }
    if (result == private_hiding_graph::Retirement::Ready) {
        receiver.state = Graph::Retired; receiver.reason = "retired"; ++receiver.retired; receiverSpawned = false;
        AIMP_INFO("full-player traversal: private graph %08X retired", receiver.composite);
    }
}
const char* CreateGraph(const FullPlayerNativeContext& c, uint32_t composite, uint32_t generation) {
    if (receiver.lease.retired && !private_hiding_graph::RearmIfRetired(receiver.lease)) return "traversal_lease_unreusable";
    receiver.lease.ownerBody = c.local; receiver.lease.ownerId = Word(c.local + 0x50);
    if (!private_hiding_graph::Create(receiver.lease, image, generation, Read, composite))
        return receiver.lease.reason && std::strcmp(receiver.lease.reason, "not_created") ? receiver.lease.reason : "traversal_factory_failed";
    receiver.composite = composite; receiver.generation = generation; receiver.copyBody = c.body; receiver.released = false;
    ++receiver.created; receiverSpawned = true;
    AIMP_INFO("full-player traversal: private graph %08X temporary=%08X for copy %08X", composite, unsigned(receiver.lease.temporary), unsigned(c.body));
    return nullptr;
}
// The command started last from the private graph is still on the copy. A ladder's idle loops until something ends it: its
// owner's next step found the body busy, was given up after kRetryMs, and the copy hung on the ladder for good. A step waits kYieldMs for the one before to end by itself, then ends it.
constexpr uint32_t kYieldMs = 250;
bool CatalogAttached(const FullPlayerNativeContext& c) {
    return receiver.command && receiver.copyBody == c.body && receiver.key.On(c.body, receiver.request);
}
void CatalogStop() {
    if (!receiver.command || !receiver.trigger) return;
    using Typed = bool(__thiscall*)(void*, void*, void*);
    { Redirect to(receiver.processor); reinterpret_cast<Typed>(image + 0x12C9A0)(reinterpret_cast<void*>(Entity(receiver.command) + 0x20), &receiver.command, &receiver.trigger); }
    receiver.stopping = true; receiver.restNext = false; receiver.stopAt = GetTickCount(); ++receiver.stopped;
}
// One step of a stopped one: forgotten once it has left the body, ended natively when its stop alone does not end it.
void CatalogStep(const FullPlayerNativeContext& c, bool copy) {
    if (!receiver.stopping) return;
    if (!copy || !CatalogAttached(c)) { receiver.stopping = false; receiver.request = 0; return; }
    const auto step = wa::AfterStop(GetTickCount() - receiver.stopAt, Word(c.body + 0x3570) == receiver.request, Word(receiver.request + 0x2C));
    if (step == wa::StopStep::Retire && RetireRequest(c.body, receiver.request, false)) ++receiver.forced;
    else if (step == wa::StopStep::SendAgain) { receiver.stopping = false; CatalogStop(); }
}
bool CatalogYields(const FullPlayerNativeContext& c) {
    if (!CatalogAttached(c)) return false;
    if (!receiver.stopping && (Rests(receiver.lastLeaf) || GetTickCount() - receiver.pendingSince >= kYieldMs)) CatalogStop();
    return true;
}

// Start `cue` on the copy: nullptr when started, else why not (retry/refuse).
const char* Start(const FullPlayerNativeContext& c, const fpi::TraversalCue& cue) {
    Instance inst{};
    if (!CatalogAt(cue.index, inst)) return "unknown_instance";
    const uint32_t markerId = MarkerOf(inst.composite, cue.leaf);
    if (!markerId) return "unknown_leaf";
    // A command request the copy is still building (hiding, a previous cue) is not overridden.
    if (CatalogYields(c)) return "previous_still_playing";
    if (Word(c.body + 0x3570) || Word(c.body + 0x3574)) return "copy_request_busy";
    uintptr_t branch = 0, command = 0, marker = 0, actor = 0, trigger = 0, processor = 0;
    auto fail = [&](const char* why) { Release(trigger, true); Release(actor); Release(command); Release(marker); Release(branch); return why; };
    uintptr_t parent = receiver.lease.composite;
    if (inst.branch) { if (!Child(parent, inst.branch, branch)) return fail("branch_missing"); parent = branch; }
    if (!Child(parent, cue.leaf, command) || Word(Entity(command) + 0x20) != image + kCommandInterface) return fail("command_missing");
    if (!Child(parent, markerId, marker)) return fail("marker_missing");
    using Set = void(__cdecl*)(void*, const float*);
    reinterpret_cast<Set>(image + 0x4BC500)(&marker, cue.matrix);
    if (const char* why = ActorFor(c, actor, processor)) return fail(why);
    using Message = uintptr_t*(__thiscall*)(void*, uintptr_t*, void*, uint32_t, uint32_t, const void*);
    reinterpret_cast<Message>(image + 0x526FF0)(reinterpret_cast<void*>(Word(image + 0x134EF40)), &trigger, &actor, 0x10000000, 0, nullptr);
    if (!trigger) return fail("trigger_missing");
    if (!BeginOnCopy(c, processor, command, trigger)) return fail("reached_own_player");
    // The previous command is replaced (the engine's own next loop does the same).
    ReleaseCommand();
    receiver.branch = branch; receiver.command = command; receiver.marker = marker; receiver.actor = actor; receiver.trigger = trigger;
    receiver.processor = processor; receiver.request = Word(c.body + 0x3574) ? Word(c.body + 0x3574) : Word(c.body + 0x3570);
    receiver.key.Take(receiver.request);
    Show(c.body, receiver.request, cue.leaf);
    receiver.lastLeaf = cue.leaf; receiver.lastIndex = cue.index; receiver.lastStartedAt = GetTickCount();
    std::memcpy(receiver.lastMatrix, cue.matrix, sizeof(receiver.lastMatrix)); receiver.restNext = wa::RestAfter(cue.leaf) != 0;
    receiver.lastPos[0] = cue.matrix[3]; receiver.lastPos[1] = cue.matrix[7]; receiver.lastPos[2] = cue.matrix[11];
    return nullptr;
}

bool WorldAttached() { return world.key.On(world.body, world.request); }
void WorldRelease(bool sameLevel = true) {
    driveBody.store(0, std::memory_order_release); if (world.command) shownBody.store(0, std::memory_order_release);
    AcquireSRWLockExclusive(&takenLock); takenRequest = 0; const bool unbind = taken.Release(); ReleaseSRWLockExclusive(&takenLock);
    if (unbind && sameLevel && world.command && world.actor) {      // what the dropped last event would have done (12C5C0)
        using Unbind = void(__thiscall*)(void*, void*, void*);
        reinterpret_cast<Unbind>(Word(Word(Entity(world.command)) + 0x98))(reinterpret_cast<void*>(Entity(world.command)), &world.command, &world.actor);
    }
    if (world.command) Unmute(Entity(world.command), false);
    Release(world.trigger, true); Release(world.actor); Release(world.command);
    world.processor = world.body = world.request = 0; world.ending = world.stopSent = world.replaced = false; world.stopAt = 0;
}
void WorldStop() {
    if (world.stopSent || !world.command || !world.trigger) return;
    driveBody.store(0, std::memory_order_release);
    // This machine's own player is on the same command: nothing of its script may hear of this stop. The request alone is ended (AfterStop).
    if (takenRequest.load(std::memory_order_acquire)) { world.stopSent = true; world.stopAt = GetTickCount() - wa::kStopGraceMs; ++world.stopped; return; }
    using Typed = bool(__thiscall*)(void*, void*, void*);
    Redirect to(world.processor);
    reinterpret_cast<Typed>(image + 0x12C9A0)(reinterpret_cast<void*>(Entity(world.command) + 0x20), &world.command, &world.trigger);
    world.stopSent = true; world.stopAt = GetTickCount(); ++world.stopped;
}
std::atomic<uint32_t> cannotShow{0};      // the serial of the owner's animation that did not start here (FullPlayerTraversalCannotShow)
// Its owner has let go of the device and is on its way already: nothing to blend out of.
bool OwnerWalkedOff(uintptr_t body) {
    copy_sight::Owner owner; float at[3]{};
    if (!Config::Get().copyFollowsBusy || !FullPlayerRemoteSightSample(body, owner) || !owner.valid || owner.ageMs > 300) return false;
    for (unsigned i = 0; i < 3; ++i) { const uint32_t w = Word(body + 0x70 + 4 * i); std::memcpy(at + i, &w, 4); }
    const float x = owner.root[0] - at[0], z = owner.root[2] - at[2];
    return x * x + z * z > 0.4f * 0.4f;
}
// One step of the running one: released once its request has left the body.
void WorldStep(const FullPlayerNativeContext& c, bool copy, uint32_t generation) {
    if (!world.command) return;
    if (!copy || c.body != world.body || generation != world.generation) { WorldRelease(generation == world.generation); return; }
    if (Word(Word(c.body + 0x36C)) == image + kAuthoredAction) { world.actionSeenAt = GetTickCount(); ++world.seen; }
    if (!WorldAttached()) {
        if (!world.ending && !world.actionSeenAt) AIMP_WARN("full-player traversal: animation %08X:%08X left the copy after %u ms without having played (state %u)", world.leaf, world.parent, unsigned(GetTickCount() - world.startedAt), Word(world.request + 0x2C));
        if (const bool zoned = partsLever && wa::ZoneOf(world.leaf); !world.ending && (zoned || wa::PlaysForBoth(world.leaf, world.parent)))
            beginAgain.Ended(uint16_t(receiver.applied), GetTickCount() - world.startedAt, GetTickCount(), zoned ? wa::kZoneAgainMost : wa::kBeginAgainMost);
        ++world.finished; WorldRelease(); return;
    }
    if (!world.ending) return;
    WorldStop();
    const uint32_t since = GetTickCount() - world.stopAt, state = Word(world.request + 0x2C);
    const auto step = wa::AfterStop(world.replaced || OwnerWalkedOff(c.body) ? since + wa::kStopGraceMs : since, Word(world.body + 0x3570) == world.request, state);
    if (step == wa::StopStep::Retire) {
        if (RetireRequest(world.body, world.request, false) && (++world.forced <= 12 || !(world.forced & 31)))
            AIMP_INFO("full-player traversal: animation %08X:%08X did not end by its stop (state %u, %u ms); ended natively (%u so far)", world.leaf,
                world.parent, state, since, world.forced);
    } else if (step == wa::StopStep::SendAgain) world.stopSent = false;
}
const char* WorldStart(const FullPlayerNativeContext& c, const fpi::TraversalCue& cue, uint32_t generation) {
    if (world.command) { world.ending = world.replaced = true; WorldStep(c, true, generation); if (world.command) return "previous_still_playing"; }
    if (CatalogYields(c)) return "previous_still_playing";
    if (Word(c.body + 0x3570) || Word(c.body + 0x3574)) return "copy_request_busy";
    const auto manager = reinterpret_cast<void*>(Word(image + 0x134EF40));
    if (ZoneWaits(manager, cue, generation)) return "its_zone_loads";
    if (const auto* scene = partsLever && Config::Get().remoteStages ? ds::SceneInstead(cue.leaf) : nullptr; scene && !ownUse.Uses(cue.parent)) if (const auto e = EntityOf(manager, scene->scene, cue.parent)) {
        Mute(e); Unmute(e, false, scene->quietMs); SceneRelayPartnerPlays(scene->scene, cue.parent); sceneStartUntil = GetTickCount() + 1500; sceneStartLeaf = cue.leaf;
        if (const char* why = BeatRelayCallPin(manager, scene->scene, cue.parent, ds::kPinPlay)) { sceneStartLeaf = 0; Unmute(e, true); ++cueParts.refused; cueParts.last = why; }
        else AIMP_INFO("full-player traversal: scene %08X:%08X runs here for its parts (the copy's %08X)", scene->scene, cue.parent, cue.leaf); }
    const uint32_t pair[2] = {cue.leaf, cue.parent};
    uintptr_t command = 0, actor = 0, trigger = 0, processor = 0;
    auto fail = [&](const char* why) { Release(trigger, true); Release(actor); Release(command); return why; };
    using Resolve = uintptr_t*(__thiscall*)(void*, uintptr_t*, const void*);
    reinterpret_cast<Resolve>(image + 0x5236A0)(manager, &command, pair);
    if (!command || !Entity(command) || Word(Entity(command) + 12) != cue.leaf) return fail("command_not_loaded");
    if (Word(Entity(command) + 0x20) != image + kCommandInterface) return fail("not_a_play_animation");
    // Bound characters (12C9A0: entity vt+88): this machine's own player is using the same device.
    using Bindings = unsigned(__thiscall*)(void*, void*);
    bool joins = false;
    if (reinterpret_cast<Bindings>(Word(Word(Entity(command)) + 0x88))(reinterpret_cast<void*>(Entity(command)), &command)) joins = true;
    if (joins && !wa::PlaysForBoth(cue.leaf, cue.parent)) return fail("own_player_uses_it");
    if (const char* why = ActorFor(c, actor, processor)) return fail(why);
    using Message = uintptr_t*(__thiscall*)(void*, uintptr_t*, void*, uint32_t, uint32_t, const void*);
    reinterpret_cast<Message>(image + 0x526FF0)(manager, &trigger, &actor, 0x10000000, 0, nullptr);
    if (!trigger) return fail("trigger_missing");
    Mute(Entity(command)); if (joins) joining.store(c.body, std::memory_order_release);
    const bool begun = BeginOnCopy(c, processor, command, trigger);
    const auto request = !begun ? 0u : Word(c.body + 0x3574) ? Word(c.body + 0x3574) : Word(c.body + 0x3570);
    if (joins) {                                      // the outputs are this player's again at once; the copy's request goes on unheard
        if (request) { AcquireSRWLockExclusive(&takenLock); taken.Take(request, cue.leaf, cue.parent); takenRequest.store(request, std::memory_order_release); ReleaseSRWLockExclusive(&takenLock); }
        joining.store(0, std::memory_order_release); Unmute(Entity(command), true);
    }
    if (!begun) { Unmute(Entity(command), false); return fail("reached_own_player"); }
    if (!request) { Unmute(Entity(command), false); return fail("start_made_no_request"); }
    world.command = command; world.actor = actor; world.trigger = trigger; world.processor = processor; world.body = c.body; world.request = request; world.key.Take(request);
    entity_path::Path path; const bool known = entity_path::Capture(Entity(command), Read, path); Show(c.body, request, cue.leaf, known && path.count > 1 ? path.ids[path.count - 2] : 0);
    world.leaf = cue.leaf; world.parent = cue.parent; world.startedAt = GetTickCount(); world.generation = generation; world.actionSeenAt = 0;
    ++world.started;
    uint32_t toolParent = cue.parent; const wa::PropDevice* tool = nullptr;
    if (known) tool = StageBegin(manager, path, c.body, toolParent);
    if (!tool) { tool = wa::PropFor(cue.leaf); toolParent = cue.parent; }
    PropBegin(manager, tool, toolParent, c.body, toolParent == cue.parent && path.count ? path.ids.data() : nullptr, path.count ? path.count - 1 : 0);
    SoundStart(manager, wa::SoundOfCue(cue.leaf), cue.parent);
    if (actionHook && Config::Get().remoteAnimationTime) { drivenTime = -1.f; driveSerial = cue.serial; ++driveResets; driveBody.store(c.body, std::memory_order_release); }
    return nullptr;
}
}  // namespace

bool FullPlayerTraversalStartingCopy() { return startingCopy; }
bool FullPlayerTraversalStepLater(uint32_t leaf, uint32_t parent, uint32_t pin) {
    const auto ms = ds::LateMs(leaf, pin); if (!ms || !Config::Get().remoteProps) return false;
    AcquireSRWLockExclusive(&lock); const bool room = partsLever && laterCount < std::size(laterPins);
    if (room) laterPins[laterCount++] = {leaf, parent, pin, GetTickCount() + ms, 0, false};
    ReleaseSRWLockExclusive(&lock); return room;
}
bool FullPlayerTraversalDropsSceneStart(uint32_t leaf, uintptr_t body) {
    if (!leaf || leaf != sceneStartLeaf.load(std::memory_order_acquire) || int32_t(GetTickCount() - sceneStartUntil.load()) > 0 || !body || !FullPlayerCopyOwnsBody(body)) return false;
    sceneStartLeaf = 0; AIMP_INFO("full-player traversal: the scene's own start of %08X on the copy is dropped: it plays it already", leaf); return true;
}
bool FullPlayerTraversalOpenedHere(uint32_t leaf, uint32_t parent) { return leaf && (openedHere.load() == (uint64_t(leaf) << 32 | parent) || raised.Has(leaf, parent)); }
bool FullPlayerTraversalDropsEvent(const uint32_t* receiver, uint32_t type) {
    if (!receiver) return false;
    if (const auto body = joining.load(std::memory_order_acquire); body && wa::JoinDrops(body, reinterpret_cast<uintptr_t>(receiver))) return true;
    if (!takenRequest.load(std::memory_order_acquire)) return false;
    uint32_t pair[2]{}; if (!Copy(reinterpret_cast<uintptr_t>(receiver), pair, sizeof(pair))) return false;
    AcquireSRWLockExclusive(&takenLock); const bool drop = taken.Drops(reinterpret_cast<uintptr_t>(receiver), pair, type); ReleaseSRWLockExclusive(&takenLock);
    return drop;
}
const char* FullPlayerTraversalCopyActor(const FullPlayerNativeContext& c, uintptr_t& actor, uintptr_t& processor) { return ActorFor(c, actor, processor); }
bool FullPlayerTraversalCopyBegin(const FullPlayerNativeContext& c, uintptr_t processor, uintptr_t& command, uintptr_t& trigger) { return BeginOnCopy(c, processor, command, trigger); }
void FullPlayerTraversalCopyPrepare(uintptr_t processor, uintptr_t& command, uintptr_t& trigger) {
    using Typed = bool(__thiscall*)(void*, void*, void*);
    Redirect to(processor); reinterpret_cast<Typed>(image + 0x130720)(reinterpret_cast<void*>(Entity(command) + 0x20), &command, &trigger);
}
void FullPlayerTraversalCopyStop(uintptr_t processor, uintptr_t& command, uintptr_t& trigger) {
    using Typed = bool(__thiscall*)(void*, void*, void*);
    Redirect to(processor); reinterpret_cast<Typed>(image + 0x12C9A0)(reinterpret_cast<void*>(Entity(command) + 0x20), &command, &trigger);
}
namespace { std::atomic<bool> partnerLeft{false}; }
void FullPlayerTraversalRetire() { partnerLeft = true; }
bool FullPlayerTraversalCannotShow(uint16_t serial) { return serial && cannotShow.load(std::memory_order_relaxed) == serial; }
bool FullPlayerTraversalRetired() {
    AcquireSRWLockShared(&lock); const bool held = world.command || receiver.state == Graph::Ready || receiver.state == Graph::Retiring; ReleaseSRWLockShared(&lock);
    return !held;
}
uintptr_t FullPlayerTraversalPropInHand() { return prop.hold.device ? prop.prop : 0; }
bool FullPlayerTraversalPropPlayer(uintptr_t entity, uintptr_t& body) {
    body = 0;
    if (!entity || entity != prop.answering.load(std::memory_order_acquire)) return false;
    if (int32_t(GetTickCount() - prop.answerUntil.load()) > 0) { prop.answering = 0; return false; }
    const auto b = prop.answerBody.load(); if (!b || !FullPlayerCopyOwnsBody(b)) return false;
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&prop.answers)); body = b; return true;
}
namespace {
// The last word of a tool that was given back at this player's press (world_animation.h kReturnMs).
bool ReturnedSays(uintptr_t entity, uint32_t key) {
    auto& slot = key == wa::kOutDetached ? prop.returned : prop.returnedProp;
    if (slot.load(std::memory_order_relaxed) != entity || int32_t(GetTickCount() - prop.returnedUntil.load()) > 0) return false;
    slot = 0; if (key == wa::kOutDetached) { prop.asked = 0; prop.answering = 0; }
    ++prop.returnedDropped; return true;
}
void Return(uintptr_t node, uintptr_t shown) { prop.returnedUntil = GetTickCount() + wa::kReturnMs; prop.returnedProp = shown; prop.returned = node; }
// Twin only: the next output `key` of an entity `leaf` is lost, as whatever will be lost one day (twin-animate:lose:<LEAF>:<KEY>).
std::atomic<uint32_t> loseLeaf{0}, loseKey{0}, lost{0};
}  // namespace
bool FullPlayerTraversalMuted(uintptr_t entity, uint32_t key) {
    if (loseLeaf.load(std::memory_order_relaxed) && entity && key == loseKey.load() && Word(entity + 0xC) == loseLeaf.load()) { loseLeaf = 0; ++lost; return true; }
    if (entity && (key == wa::kOutDetached || key == wa::kOutHidden) && ReturnedSays(entity, key)) return true;
    if (!entity || !IsMuted(entity)) return false;
    // The node has read its player, and the tool that left the copy has said its last: swallowed, and nothing after them is.
    if (entity == prop.asked.load(std::memory_order_relaxed) && (key == wa::kOutAttached || key == wa::kOutDetached)) {
        prop.asked = 0; prop.answering = 0; if (key == wa::kOutDetached) Unmute(entity, false, 0); }
    else if (key == wa::kOutHidden && entity == prop.tailProp.load(std::memory_order_relaxed)) { prop.tailProp = 0; Unmute(entity, false, 0); }
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&world.outputsDropped));
    return true;
}
namespace {
// Twin only: start (or stop) an authored CMD_PlayAnimation on this process's own player, as its script would.
struct Lever { uint32_t leaf = 0, parent = 0, letGoAt = 0; uintptr_t request = 0; RequestKey key; bool stop = false, armed = false, partner = false; uintptr_t command = 0, trigger = 0, actor = 0; const char* result = "none"; } lever;
own_interaction::Watch ownInteraction; uint32_t ownFreed = 0, ownIdled = 0, ownLate = 0, ownDowned = 0; own_interaction::Down ownDown;
// The prompt this player pressed last (the icon's own pair, and what it serves), and the one that has to be on again at `due`. `pressed` under `lock`.
struct Pressed { uint32_t leaf = 0, parent = 0; bool panel = false; ds::OwnUse serves; } pressed;
struct Idle { uint32_t leaf = 0, parent = 0, due = 0; } idle;
void IdleLater(void* manager, uint32_t leaf, uint32_t parent) {
    namespace oi = own_interaction;
    AcquireSRWLockShared(&lock); const Pressed p = pressed; ReleaseSRWLockShared(&lock);
    entity_path::Path path; const auto entity = EntityOf(manager, leaf, parent);
    // A door package shows and hides its one prompt by the state of its mechanisms.
    if (!p.leaf || p.panel || !entity || !entity_path::Capture(entity, Read, path) || path.count < 2 || !p.serves.Covers(path.ids.data(), path.count - 1)) return;
    if (uint32_t pair[2]{}; leaf == oi::kCutting && path.count > 2 && ds::PairAt(path.ids.data(), path.count - 2, 0, oi::kCutDone, pair)) {
        uint8_t is = 0; const auto done = EntityOf(manager, pair[0], pair[1]); if (done && Copy(done + 0x20, &is, 1) && is) return; }
    idle = {p.leaf, p.parent, (GetTickCount() + oi::kIdleMs) | 1};
}
void IdleStep(void* manager) {
    namespace oi = own_interaction;
    if (!idle.due || int32_t(GetTickCount() - idle.due) < 0) return;
    const Idle i = idle; idle = {};
    const auto icon = EntityOf(manager, i.leaf, i.parent); if (!icon || (Word(icon + 4) & oi::kIconOn) == oi::kIconOn) return;
    const char* a = BeatRelayCallPin(manager, i.leaf, i.parent, oi::kPinEnable); const char* b = BeatRelayCallPin(manager, i.leaf, i.parent, oi::kPinShow);
    ++ownIdled; AIMP_WARN("own player: the prompt %08X:%08X stayed off after its device was let go; switched on again (%s)", i.leaf, i.parent, a ? a : b ? b : "ok");
}
void OwnInteractionStep(void* manager) {       // CATHODE section held, `lock` not
    namespace oi = own_interaction;
    static uint32_t together = 0;              // the load in which a partner was here: alone it is retail's own business
    FullPlayerNativeContext c; if (FullPlayerCopyContext(c, false) && c.body) together = CharacterSpawnGeneration();
    const auto own = npc_position_native::NativePlayer(image, Read);
    static uint32_t load = 0; if (load != CharacterSpawnGeneration()) { load = CharacterSpawnGeneration(); idle = {}; }
    IdleStep(manager);
    if (!own || together != CharacterSpawnGeneration() || !(Word(own + 0x33C) & 0xFFFF)) { ownInteraction = {}; return; }      // no player, dead
    const uint32_t leaf = Word(own + oi::kLeaf), parent = Word(own + oi::kParent);
    const bool animated = Word(own + 0x3570) || Word(own + 0x3574) || Word(Word(own + 0x36C)) == image + kAuthoredAction;
    {   // down: whatever it has in its hands is let go
        const auto playing = wa::PlaysHidingOrKill(own, [](uintptr_t at) { return Word(at); }) ? 0u : Word(own + 0x3570);
        uint32_t of[2]{}; if (playing) Copy(playing + 0x34, of, sizeof(of));
        uint8_t grabbed = 0; Copy(own + 0x297, &grabbed, 1);
        const auto act = ownDown.See(spectate_gate::downed.load(std::memory_order_relaxed) == own, leaf, playing, grabbed != 0, GetTickCount());
        if (act == oi::Down::Do::Stop) {
            IdleLater(manager, leaf, parent);
            const char* why = BeatRelayCallPin(manager, leaf, parent, oi::kStop);
            for (const auto& w : oi::kWaysOut) if (w.interaction == leaf) BeatRelayCallPin(manager, w.leaf, parent, w.pin);
            ++ownDowned; AIMP_INFO("own player: down at a device (interaction %08X:%08X, animation %08X:%08X): it is let go (%s)", leaf, parent, of[0], of[1], why ? why : "stopped by its own script");
        } else if (act == oi::Down::Do::Retire) {
            const bool ended = RetireRequest(own, playing, true); ++ownDowned;
            AIMP_INFO("own player: down in the animation %08X:%08X: ended (%d)", of[0], of[1], ended);
        }
        if (spectate_gate::downed.load(std::memory_order_relaxed) == own) { ownInteraction = {}; return; }
    }
    const auto step = ownInteraction.See(leaf, parent, animated, GetTickCount());
    if (step == oi::Step::Tell) AIMP_WARN("own player: interaction %08X:%08X holds its controls without an animation for %u s (a screen of its own?)", leaf, parent, oi::kToldMs / 1000);
    if (step != oi::Step::Free && step != oi::Step::Late) return;
    IdleLater(manager, leaf, parent);
    const char* why = BeatRelayCallPin(manager, leaf, parent, oi::kStop);
    for (const auto& w : oi::kWaysOut) if (w.interaction == leaf) BeatRelayCallPin(manager, w.leaf, parent, w.pin);
    if (step == oi::Step::Late) { ++ownLate;
        AIMP_WARN("own player: the save station %08X has not let its user go after %u s: its controls are given back (%s)", parent, oi::kStationMs / 1000, why ? why : "by its own way out"); return; }
    ++ownFreed;
    AIMP_WARN("own player: a device never began (interaction %08X:%08X, no animation for %u s): its controls are given back (%s)", leaf, parent, oi::kStuckMs / 1000, why ? why : "stopped by its own script");
}
// A CMD_PlayAnimation of the level on `body`, as its script starts it (CATHODE section held).
const char* StartAsScript(Lever& l, void* manager, uintptr_t body) {
    Release(l.trigger, true); Release(l.actor); Release(l.command); l.request = 0;
    const uint32_t pair[2] = {l.leaf, l.parent};
    using Resolve = uintptr_t*(__thiscall*)(void*, uintptr_t*, const void*);
    reinterpret_cast<Resolve>(image + 0x5236A0)(manager, &l.command, pair);
    if (!l.command || !Entity(l.command) || Word(Entity(l.command) + 0x20) != image + kCommandInterface) return "no_such_animation";
    reinterpret_cast<Resolve>(image + 0x5236A0)(manager, &l.actor, reinterpret_cast<void*>(body + 0x54));
    using Message = uintptr_t*(__thiscall*)(void*, uintptr_t*, void*, uint32_t, uint32_t, const void*);
    reinterpret_cast<Message>(image + 0x526FF0)(manager, &l.trigger, &l.actor, 0x10000000, 0, nullptr);
    if (!l.trigger) return "no_trigger";
    Begin(l.command, l.trigger);
    l.request = Word(body + 0x3574) ? Word(body + 0x3574) : Word(body + 0x3570); l.key.Take(l.request); l.letGoAt = 0;
    return l.request ? "started" : "no_request";
}
int crouchLever = 0;          // twin-animate:crouch|stand: the own player as Chr_PlayerCrouch (987C0) has it, without a press
void LeverStep(void* manager) {       // CATHODE section held, `lock` not
    if (crouchLever) {
        const auto own = npc_position_native::NativePlayer(image, Read); const bool low = crouchLever == 1; crouchLever = 0;
        using StanceFn = void(__thiscall*)(void*); if (own) { reinterpret_cast<StanceFn>(image + (low ? 0x3CAE20 : 0x3CAE90))(reinterpret_cast<void*>(own)); *reinterpret_cast<uint8_t*>(own + 0x2AF) = low; }
    }
    const auto local = npc_position_native::NativePlayer(image, Read);
    // A crank's own scene ends its player's animation; started alone, that player would hold it for good. Letting go ends it.
    if (lever.letGoAt && GetTickCount() - lever.letGoAt >= wa::kStopGraceMs) {
        if (lever.key.On(local, lever.request)) RetireRequest(local, lever.request, true);
        lever.letGoAt = 0;
    }
    if (!lever.armed) return;
    lever.armed = false;
    auto body = local;      // twin-animate:partner:...: as this machine's script would start it on the partner's copy (a vent's trap)
    if (lever.partner && !lever.stop) { FullPlayerNativeContext p; body = FullPlayerCopyContext(p, false) ? uintptr_t(p.body) : 0; if (!body) { lever.result = "no_partner"; return; } }
    using Typed = bool(__thiscall*)(void*, void*, void*);
    if (lever.stop) {
        if (lever.command && lever.trigger) { reinterpret_cast<Typed>(image + 0x12C9A0)(reinterpret_cast<void*>(Entity(lever.command) + 0x20), &lever.command, &lever.trigger); lever.result = "stopped"; lever.letGoAt = std::max<uint32_t>(GetTickCount(),1); }
        else lever.result = "nothing_started";
        return;
    }
    lever.result = StartAsScript(lever, manager, body);
}
Lever take; uintptr_t takeBody = 0;      // the own player in a ceiling vent's trap (vent_ambush.h)
}  // namespace
const char* FullPlayerTraversalTake(void* manager, uint32_t leaf, uint32_t parent) {
    const auto local = image ? npc_position_native::NativePlayer(image, Read) : 0; if (!local) return "no_own_player";
    take.leaf = leaf; take.parent = parent; take.result = StartAsScript(take, manager, local); takeBody = take.request ? local : 0;
    return take.request ? nullptr : take.result;
}
const char* FullPlayerTraversalStartOn(void* manager, uintptr_t body, uint32_t leaf, uint32_t parent) {
    if (!image || !manager || !body) return "not_ready";
    Lever once; once.leaf = leaf; once.parent = parent; const char* said = StartAsScript(once, manager, body);
    Release(once.trigger, true); Release(once.actor); Release(once.command); return once.request ? nullptr : said;
}
bool FullPlayerTraversalTaken(bool end) {
    const auto local = image ? npc_position_native::NativePlayer(image, Read) : 0;
    const bool on = takeBody && takeBody == local && take.key.On(local, take.request);
    if (on && !end) return true;
    if (on) RetireRequest(local, take.request, true);
    takeBody = 0; take.request = 0; Release(take.trigger, true); Release(take.actor); Release(take.command);
    return false;
}
void FullPlayerTraversalTell(uint32_t leaf, uint32_t parent) {
    AcquireSRWLockExclusive(&lock);
    source.waiting = false; anchorMarker = 0;
    fpi::TraversalCue cue{}; cue.kind = fpi::TraversalCue::World; cue.leaf = leaf; cue.parent = parent;
    cue.serial = uint16_t(source.cue.serial + 1); if (!cue.serial) cue.serial = 1;
    if (fpi::TraversalCueValid(cue)) { source.cue = cue; ++source.worldCues; source.lastLeaf = leaf; source.lastAt = GetTickCount(); source.playing.Start(source.lastAt); }
    ReleaseSRWLockExclusive(&lock);
}
unsigned FullPlayerTraversalStations(void* manager, float (*out)[3], unsigned capacity) {
    const char* level = active_level::Manifest().level; unsigned n = 0;
    if (!manager || !image || !level) return 0;
    for (const auto& table : device_catalog::Tables) {
        if (std::strcmp(table.level, level)) continue;
        for (unsigned i = 0; i < table.count && n < capacity; ++i) {
            const auto& p = table.points[i]; if (p.leaf != ds::kUseIcon) continue;
            const auto entity = EntityOf(manager, p.leaf, p.parent); entity_path::Path path; uint32_t pair[2]{}; float m[12]{};
            if (!entity || !entity_path::Capture(entity, Read, path) || path.count < 3 || !ds::PairAt(path.ids.data(), path.count - 2, 0, 0x7FD2B983u, pair) ||
                !EntityOf(manager, pair[0], pair[1]) || !Matrix(entity, m) || !std::isfinite(m[3] + m[7] + m[11])) continue;
            out[n][0] = m[3]; out[n][1] = m[7]; out[n][2] = m[11]; ++n;
        }
    }
    return n;
}
const char* FullPlayerTraversalTwinCommand(const std::string& command) {   // twin-animate:<LEAF>:<PARENT> | twin-animate:stop
    const auto argument = command.substr(command.find(':') + 1);
    AcquireSRWLockExclusive(&lock);
    const char* result = "animate_queued";
    if (argument == "stop") { lever.stop = lever.armed = true; }
    else if (argument == "crouch" || argument == "stand") crouchLever = argument == "crouch" ? 1 : 2;
    else if (argument.rfind("body", 0) == 0 && argument.size() == 5) { if (twin::Active()) CopyBodyForce(argument[4] - '0'); }      // the partner's whole body: off, on, crawling in the open
    else if (argument == "work0" || argument == "work1") { if (twin::Active()) CopyWorkForce(argument[4] - '0'); }      // copy_work.h
    else if (argument == "feet0" || argument == "feet1") { if (twin::Active()) CopyFeetForce(argument[4] - '0'); }
    else if (argument.rfind("gait", 0) == 0 && argument.size() == 5) { if (twin::Active()) CopyGaitForce(argument[4] - '0'); }      // copy_gait.h: walks and runs with the whole body
    else if (argument.rfind("life", 0) == 0) { if (twin::Active()) CopyLifeForce(std::atoi(argument.c_str() + 4)); }                      // copy_life.h: the parts by their sum
    else if (argument == "aim0" || argument == "aim1") { if (twin::Active()) CopyAimForce(argument[3] - '0'); }      // copy_aim.h: the gun along the look
    else if (argument == "tape0" || argument == "tape1") { if (twin::Active()) CopyPoseTape(argument[4] == '1'); }      // copy_tape.h
    else if (argument.rfind("look:", 0) == 0) { if (twin::Active()) { char* end = nullptr; lookAt.leaf = std::strtoul(argument.c_str() + 5, &end, 16); lookAt.parent = *end == ':' ? std::strtoul(end + 1, &end, 16) : 0;
        lookAt.child = *end == ':' ? std::strtoul(end + 1, &end, 16) : 0; } }
    else if (argument == "parts0" || argument == "parts1") { if (twin::Active()) partsLever = argument[5] - '0'; }
    else if (argument.rfind("watch:", 0) == 0 || argument.rfind("watchmore:", 0) == 0) { const bool more = argument[5] == 'm'; if (!more) watched.count = 0; const char* at = argument.c_str() + (more ? 10 : 6);      // a command has 64 characters
        while (*at && watched.count < std::size(watched.pair)) { char* end = nullptr; const auto l = std::strtoul(at, &end, 16), p = *end == ':' ? std::strtoul(end + 1, &end, 16) : 0ul; if (!l || !p) break;
            watched.pair[watched.count][0] = uint32_t(l); watched.pair[watched.count][1] = uint32_t(p); watched.seen[watched.count++] = -2; at = *end == ',' ? end + 1 : end; } }
    else if (argument == "pose") { if (twin::Active()) CopyPoseLog(); }          // the drawn body, frame by frame
    else if (argument == "bones") { if (twin::Active() && image) CopyPoseDump(image, npc_position_native::NativePlayer(image, Read)); }   // both skeletons to the log
    else if (argument.rfind("lose:", 0) == 0) { char* end = nullptr; const auto l = std::strtoul(argument.c_str() + 5, &end, 16), k = *end == ':' ? std::strtoul(end + 1, nullptr, 16) : 0ul;
        if (twin::Active() && l && k) { loseKey = uint32_t(k); loseLeaf = uint32_t(l); } else result = "animate_bad_argument"; }
    else {
        const bool partner = argument.rfind("partner:", 0) == 0;
        char* end = nullptr; const auto leaf = std::strtoul(argument.c_str() + (partner ? 8 : 0), &end, 16);
        const auto parent = *end == ':' ? std::strtoul(end + 1, &end, 16) : 0ul;
        if (!leaf || !parent || *end) result = "animate_bad_argument";
        else { lever.leaf = uint32_t(leaf); lever.parent = uint32_t(parent); lever.stop = false; lever.armed = true; lever.partner = partner; lever.result = "queued"; }
    }
    ReleaseSRWLockExclusive(&lock);
    return result;
}
void FullPlayerTraversalInstall(uintptr_t base) {
    if (processorHook || !base) return;
    image = base;
    // 55 8B EC 6A FF 68: push ebp; mov ebp,esp; push -1; push handler.
    uint8_t bytes[6]{}; static const uint8_t prologue[] = {0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68};
    processorHook = Copy(base + 0x4B48C0, bytes, 6) && !std::memcmp(bytes, prologue, 6) &&
        HookFunction(reinterpret_cast<void*>(base + 0x4B48C0), reinterpret_cast<void*>(&ProcessorOf), reinterpret_cast<void**>(&processorOriginal));
    // 55 8B EC 83 E4 F0: push ebp; mov ebp,esp; and esp,-10h.
    static const uint8_t update[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};
    actionHook = Copy(base + 0x256BE0, bytes, 6) && !std::memcmp(bytes, update, 6) && Word(base + kAuthoredAction + 0x20) == base + 0x256BE0 &&
        HookFunction(reinterpret_cast<void*>(base + 0x256BE0), reinterpret_cast<void*>(&UpdateAction), reinterpret_cast<void**>(&actionOriginal));
    AIMP_INFO("full-player traversal: command processor lookup (4B48C0) hook=%d, authored action's update (256BE0) hook=%d", processorHook, actionHook);
}

// This machine's own player pressed a device's prompt (UI_Icon.start; its links are not queued yet). A partner on the same device
// gives it back now: the tool leaves the copy's hand before the script asks for it, the parts go back, and every output counts again.
void FullPlayerTraversalOutput(uintptr_t entity, uint32_t key) {
    if (!image || !entity || !processorHook) return;
    if (key == 0xEFF5E3C1u && entity == prop.returned.load()) { prop.returned = 0; prop.answering = 0; return; }     // the node's "detached"
    if (key != 0x830C2104u || Word(entity) != image + 0xE3D018) return;
    entity_path::Path path; uint32_t pair[2]{};
    if (!entity_path::Capture(entity, Read, path) || !trigger_policy::PathPair(path.ids.data(), path.count, pair)) return;
    const uint32_t icon[2] = {pair[0], pair[1]}; const bool use = icon[0] == ds::kUseIcon && path.count > 2;
    if (use && !trigger_policy::PathPair(path.ids.data(), path.count - 1, pair)) return;          // from here on: the instance the wrapper lies in
    // A press that is missed here leaves the device with the partner: worth a few milliseconds when a reader holds the lock. (Never this
    // thread: a prompt's start comes from the HUD, not from a pin run under it.)
    for (unsigned tries = 0; !TryAcquireSRWLockExclusive(&lock); ++tries) { if (tries > 400) { AIMP_WARN("full-player traversal: a press on a device was not seen (busy)"); return; } Sleep(tries < 200 ? 0 : 1); }
    ownUse.Press(pair[1], GetTickCount()); ownUse.Scope(path.ids.data(), path.count);
    pressed = {icon[0], icon[1], use && path.ids[path.count - 2] == ds::kPanelIcon, ownUse};
    void* const manager = reinterpret_cast<void*>(Word(image + 0x134EF40));
    if (const auto now = GetTickCount(); prop.tail.Lasts(now) && (prop.tail.parent == pair[1] || ownUse.Covers(prop.path, prop.depth))) {
        Unmute(prop.tail.node, true); Unmute(prop.tail.prop, true); prop.tailProp = 0;
        if (prop.tail.Ran(now) || !prop.asked.load()) { prop.asked = 0; prop.answering = 0; } else Return(prop.tail.node, prop.tail.prop);
        AIMP_INFO("full-player traversal: this machine's player takes a device %u ms after the partner's tool left it; it is its own from here", unsigned(now - prop.tail.at));
        ++prop.tailsCut; prop.tail = {};
    }
    if (stages.lastPart && (stages.lastParent == pair[1] || ownUse.Covers(stages.path, stages.depth))) { Unmute(stages.lastPart, true); stages.lastPart = 0; }
    if (stages.hold.device && (stages.hold.parent == pair[1] || ownUse.Covers(stages.path, stages.depth))) {
        ++ownTakes;
        SoundCut(manager, StageSoundParent());        // queued before its own script starts them for this player
        if (stages.hold.Timed()) WriteFloat(manager, stages.time, stages.hold.device->start);
        if (stages.hold.device->stops) StagePin(manager, stages.part[0], stages.part[1], ds::kPinStop);
        StageForget("own player took the device");
    }
    if (cueParts.row && (cueParts.parent == pair[1] || ownUse.Covers(cueParts.path, cueParts.depth))) PartsEnd(manager);
    if (prop.hold.device && (prop.hold.parent == pair[1] || ownUse.Covers(prop.path, prop.depth))) {
        const auto node = prop.node, shown = prop.prop; const char* name = prop.hold.device->name;
        PropDetach(manager, "this machine's player takes the device"); Return(node, shown); prop.tail = {};
        Unmute(node, true); Unmute(shown, true);
        AIMP_INFO("full-player traversal: %s %08X: this machine's player takes it while the partner is on it", name, pair[1]);
    }
    ReleaseSRWLockExclusive(&lock);
}
void FullPlayerTraversalSourceStarted(uintptr_t base, uintptr_t entity, uintptr_t bound) {
    if (!base || !entity || !bound) return;
    image = base;
    if (bound != npc_position_native::NativePlayer(base, Read)) return;
    if (Word(entity + 0x20) != base + kCommandInterface) return;
    if (receiverSpawned && private_hiding_graph::RetainedEntity(receiver.lease, entity)) return;
    entity_path::Path path;
    const bool captured = entity_path::Capture(entity, Read, path);
    AcquireSRWLockExclusive(&lock);
    source.lastCount = 0;
    if (captured) for (unsigned i = 0; i < path.count && i < 8; ++i) source.lastPath[source.lastCount++] = path.ids[i];
    ReleaseSRWLockExclusive(&lock);
    if (!captured) { AcquireSRWLockExclusive(&lock); ++source.unmatched; ReleaseSRWLockExclusive(&lock); return; }
    const unsigned catalog = CatalogCount();
    for (uint8_t i = 0; i < catalog; ++i) {
        Instance inst{};
        if (!CatalogAt(i, inst)) break;
        const unsigned n = inst.path.count, extra = inst.branch ? 2u : 1u;
        if (path.count != n + extra) continue;
        bool same = true;
        for (unsigned k = 0; k < n && same; ++k) same = path.ids[k] == inst.path.ids[k];
        if (!same || (inst.branch && path.ids[n] != inst.branch)) continue;
        const uint32_t leaf = path.ids[path.count - 1];
        const Leaf* known = LeafOf(inst.composite, leaf);
        fpi::TraversalCue cue{}; cue.index = i; cue.leaf = leaf;
        bool ok = false;
        // 4C2900 on a PositionMarker reads its composite's world transform (the ladder's
        // traversal instance sent the ladder foot for
        // the top exit), not the marker the script moved rung by rung. The cue takes
        // that rotation turned by the marker's authored yaw, and the source player's
        // root at this start: the animation begins where its owner stands.
        float root[3]{};
        if (known && Copy(bound + 0x70, root, sizeof(root))) {
            uintptr_t marker = 0;
            if (Child(Word(entity + 8), known->marker, marker) && Matrix(Entity(marker), cue.matrix)) {
                RotateY(cue.matrix, known->yaw);
                cue.matrix[3] = root[0]; cue.matrix[7] = root[1]; cue.matrix[11] = root[2];
                ok = true;
            }
            Release(marker);
        }
        AcquireSRWLockExclusive(&lock);
        if (!ok) ++source.noMarker;
        else {
            ++source.markerReads;
            cue.serial = uint16_t(source.cue.serial + 1); if (!cue.serial) cue.serial = 1;
            if (fpi::TraversalCueValid(cue)) {
                source.pending = cue; source.waiting = true; source.pendingAt = GetTickCount(); anchorReady = false;
                anchorRest = Rests(leaf); anchorMarker.store(actionHook ? known->marker : 0, std::memory_order_release);
                source.pendingMarker = known->marker;
                source.playing.Start(GetTickCount()); ++source.captures; source.lastLeaf = leaf; source.lastAt = GetTickCount();
            }
        }
        ReleaseSRWLockExclusive(&lock);
        return;
    }
    const uint32_t leaf = path.ids[path.count - 1];
    uint32_t pair[2]{};
    AcquireSRWLockExclusive(&lock);
    // ... or is using at this moment: what the copy's request still has to say is dropped where it says it, before the outputs count again.
    if (world.command && Entity(world.command) == entity && WorldAttached()) {
        uint32_t of[2]{}; using Pair = uint32_t*(__thiscall*)(void*, uint32_t*); reinterpret_cast<Pair>(image + 0x4C3360)(reinterpret_cast<void*>(entity), of);
        AcquireSRWLockExclusive(&takenLock); taken.Take(world.request, of[0], of[1]); takenRequest.store(world.request, std::memory_order_release);
        const auto count = taken.taken; ReleaseSRWLockExclusive(&takenLock);
        if (count <= 12) AIMP_INFO("full-player traversal: this machine's player starts %08X:%08X while the partner's copy is on it; the copy's end no longer reaches the script", of[0], of[1]);
    }
    Unmute(entity, true);     // this player uses the device the copy last used: its script answers again
    {   // its use of a device wins over the partner's: nothing of ours writes there any more
        const auto m = ds::Find(path.ids.data(), path.count); uint32_t part[2]{};
        stages.ownParent = 0; stages.ownPart[0] = stages.ownPart[1] = 0;
        if (const auto* o = ds::OpeningOf(leaf)) { ds::PairAt(path.ids.data(), path.count - 1, o->inside, o->part, openings.own); ds::PairAt(path.ids.data(), path.count - 1, 0, o->opened, openings.ownOpened); }
        if (m.device && ds::PairAt(path.ids.data(), m.depth, 0, 1, part)) {
            stages.ownParent = part[1];
            const uint32_t own = m.stage == ds::Stage::Intro ? m.device->introPart : m.stage == ds::Stage::Crank ? 0x6B1B09EBu : m.device->part;
            if (!ds::PairAt(path.ids.data(), m.depth, m.device->inside, own, stages.ownPart)) stages.ownPart[0] = 0;
            if (stages.hold.device && stages.hold.parent == stages.ownParent) StageForget("own player took the device");
            if (prop.hold.device && prop.hold.parent == stages.ownParent) {
                Unmute(prop.node, true); Unmute(prop.prop, true); prop.hold.Clear(); prop.node = prop.character = prop.prop = 0; prop.last = "own player took the device"; }
        }
    }
    if (prop.hold.device && path.count >= 2) {   // ... and its tool is this player's now: forgotten here, never detached by the copy
        uint32_t own[2]{};
        if (trigger_policy::PathPair(path.ids.data(), path.count, own) && own[1] == prop.hold.parent) {
            Unmute(prop.node, true); Unmute(prop.prop, true); prop.hold.Clear(); prop.node = prop.character = prop.prop = 0; prop.last = "own player took the device"; }
    }
    if (wa::OwnedElsewhere(leaf)) ++source.ownedElsewhere;
    else if (!level_scripts::Active() || !trigger_policy::PathPair(path.ids.data(), path.count, pair)) ++source.unmatched;
    else {
        source.waiting = false; anchorMarker = 0;
        fpi::TraversalCue cue{}; cue.kind = fpi::TraversalCue::World; cue.leaf = pair[0]; cue.parent = pair[1];
        cue.serial = uint16_t(source.cue.serial + 1); if (!cue.serial) cue.serial = 1;
        if (fpi::TraversalCueValid(cue)) { source.cue = cue; ++source.worldCues; source.lastLeaf = leaf; source.lastAt = GetTickCount(); source.playing.Start(source.lastAt); }
    }
    ReleaseSRWLockExclusive(&lock);
}

fpi::TraversalCue FullPlayerTraversalSourceCue() {
    AcquireSRWLockShared(&lock); auto cue = source.cue; const bool playing = source.playing.active; const auto started = source.lastAt; ReleaseSRWLockShared(&lock);
    if (cue.kind == fpi::TraversalCue::World && playing) {     // the time of this animation, not of the one before it
        const auto at = ownTimeAt.load(); const float t = ownTime.load();
        if (at && int32_t(at - started) > 0 && GetTickCount() - at < 1000 && t >= 0 && t <= 3600.f) cue.time = t;
        float hands[6];                                          // ... and where its hands are (copy_pose.h ReachFor)
        if (image && CopyPoseOwnHands(image, npc_position_native::NativePlayer(image, Read), hands)) std::memcpy(cue.hands, hands, sizeof(hands));
        if (!fpi::TraversalCueValid(cue)) std::memset(cue.hands, 0, sizeof(cue.hands));
    }
    return cue;
}

bool FullPlayerTraversalPrivateOutput(uintptr_t entity) {
    if (!entity) return false;
    if (IsMuted(entity)) { InterlockedIncrement(reinterpret_cast<volatile LONG*>(&world.outputsDropped)); return true; }
    if (!receiverSpawned) return false;
    if (!private_hiding_graph::RetainedEntity(receiver.lease, entity)) return false;
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&receiver.outputsDropped));
    return true;
}

void FullPlayerTraversalPhase(uintptr_t base, void* manager, unsigned mode) {
    if (!Config::Get().remoteTraversal || mode == 1 || mode == 2 || !base) return;
    // Source side: while the local player plays an authored traversal its action
    // service is not updated; keep the State stream (root, cue) alive meanwhile.
    {
        const auto own = npc_position_native::NativePlayer(base, Read);
        const bool authored = own && Word(Word(own + 0x36C)) == base + kAuthoredAction;
        AcquireSRWLockExclusive(&lock);
        if (source.waiting) {
            const bool ready = anchorReady.load(std::memory_order_acquire);
            if (ready || GetTickCount() - source.pendingAt > kAnchorMs || !actionHook) {
                auto cue = source.pending; source.waiting = false; anchorMarker = 0;
                if (ready) {
                    if (Rests(cue.leaf)) ++source.restAnchors; else if (++source.anchored <= 6) AIMP_INFO("full-player traversal: leaf %08X is anchored at (%.2f, %.2f, %.2f), its owner stood at (%.2f, %.2f, %.2f)",
                        cue.leaf, anchor[3], anchor[7], anchor[11], cue.matrix[3], cue.matrix[7], cue.matrix[11]);
                    std::memcpy(cue.matrix, anchor, sizeof(anchor));
                    source.lastAnchor.marker = source.pendingMarker; source.lastAnchor.at = GetTickCount(); source.lastAnchor.index = cue.index;
                    std::memcpy(source.lastAnchor.matrix, anchor, sizeof(anchor));
                } else {
                    const auto& last = source.lastAnchor; const uint32_t seen = anchorSeen.load();
                    // The step before this rest stood on the same marker.
                    const bool step = Rests(cue.leaf) && last.marker == source.pendingMarker && last.index == cue.index && GetTickCount() - last.at < 4000;
                    if (step) { std::memcpy(cue.matrix, last.matrix, sizeof(last.matrix)); ++source.restsByLast; } else ++source.unanchored;
                    if (source.restsByLast + source.unanchored <= 12) AIMP_INFO("full-player traversal: leaf %08X found no anchor in %u ms (its marker %08X, the animation's %08X at %.2f s); %s",
                        cue.leaf, unsigned(GetTickCount() - source.pendingAt), source.pendingMarker, seen, anchorTime.load(), step ? "the step before it stood on the same one" : "its owner's place is taken");
                }
                cue.serial = uint16_t(source.cue.serial + 1); if (!cue.serial) cue.serial = 1;
                if (fpi::TraversalCueValid(cue)) source.cue = cue;
            }
        }
        if (source.playing.Step(authored, GetTickCount())) {
            source.cue.kind = fpi::TraversalCue::WorldEnd; source.cue.index = 0; ++source.worldEnds;
            if (!source.cue.parent) source.cue.parent = source.cue.leaf;      // a ladder's, named by its leaf alone
            if (!++source.cue.serial) source.cue.serial = 1;
        }
        const bool traversing = source.playing.active || (source.lastAt && GetTickCount() - source.lastAt < kSourceRefreshMs);
        ReleaseSRWLockExclusive(&lock);
        if (traversing && FullPlayerSourceTraversalRefresh(GetTickCount(), authored ? 30 : 60)) InterlockedIncrement(reinterpret_cast<volatile LONG*>(&sourceRefreshes));
    }
    image = base;
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + 0x134EF48);
    EnterCriticalSection(section);
    if (Word(base + 0x134EF40) != reinterpret_cast<uintptr_t>(manager)) { LeaveCriticalSection(section); return; }
    LeverStep(manager);
    OwnInteractionStep(manager);
    AcquireSRWLockExclusive(&lock);
    auto& r = receiver;
    FullPlayerNativeContext c;
    const bool copy = FullPlayerCopyContext(c, true);
    const auto generation = CharacterSpawnGeneration();
    if (r.state == Graph::Ready && r.generation != generation) { r.state = Graph::Failed; r.reason = "generation_changed"; receiverSpawned = false; }
    if (r.state == Graph::Ready && (!copy || c.body != r.copyBody)) r.state = Graph::Retiring;
    fpi::Frame frame; bool fresh = false;
    const bool remote = copy && FullPlayerRemoteLatestFrame(c.body, frame, fresh);
    const auto& cue = frame.traversal;
    if (partnerLeft.exchange(false) && copy) { world.ending = world.command != 0; if (CatalogAttached(c) && !r.stopping) CatalogStop(); }
    // It lies unseen where the partner's hand let go of it: seen again as this player's own hand has it, not before.
    if (prop.gone[0] && source.playing.active && source.cue.kind == fpi::TraversalCue::World && source.cue.parent == prop.gone[1]) if (const auto* d = wa::PropFor(source.cue.leaf); d && d->prop == prop.gone[0] && ownTime.load() >= d->inAt && ownTime.load() < d->inAt + 1.f && GetTickCount() - ownTimeAt.load() < 200) {
        BeatRelayCallPin(manager, prop.gone[0], prop.gone[1], wa::kPinShow); prop.gone[0] = 0; }
    ownUse.Step(source.playing.active, GetTickCount()); StrayStep(npc_position_native::NativePlayer(image, Read));
    WorldStep(c, copy, generation); CatalogStep(c, copy); PropStep(manager, copy, copy ? c.body : 0, remote && cue.kind == fpi::TraversalCue::World && cue.serial == r.applied && cue.parent == prop.hold.parent ? cue.time : -1.f);
    StageStep(manager, copy, copy ? c.body : 0, remote && cue.kind == fpi::TraversalCue::World && world.command && cue.serial == r.applied, frame.sequence, cue.time);
    ZoneStep(manager, generation, remote && cue.kind == fpi::TraversalCue::World && cue.serial == zoneAsked.serial);
    PartsStep(manager, copy, copy ? c.body : 0, remote && cue.kind == fpi::TraversalCue::World && cue.serial == r.applied, frame.sequence, cue.time);
    // A scene on the copy has no head phase either: after 1.5 s its pose was stale and the body drawn as the bare clip (the lift part).
    if (copy && !world.command && sceneToldAt.load() && GetTickCount() - sceneToldAt.load() < 400) FullPlayerAimKeepPose(c.body);
    if (copy && world.command) {      // no head phase inside the animation: its pose is kept published, its hands follow the owner's
        FullPlayerAimKeepPose(c.body);
        if (remote && cue.kind == fpi::TraversalCue::World) CopyPoseOwnerHands(c.body, cue.hands, GetTickCount());
    }
    if (remote && cue.kind == fpi::TraversalCue::World && cue.serial == r.applied && !world.command && (wa::PlaysForBoth(cue.leaf, cue.parent) || (partsLever && wa::ZoneOf(cue.leaf))) && beginAgain.Due(cue.serial, GetTickCount())) {
        r.applied = r.pending = 0; AIMP_INFO("full-player traversal: animation %08X:%08X was over at once; begun again on the copy (try %u)", cue.leaf, cue.parent, beginAgain.tries); }
    if (remote && cue.serial && cue.serial != r.applied && cue.kind) {
        if (cue.serial != r.pending) { r.pending = cue.serial; r.pendingSince = GetTickCount(); r.lastPendingWhy = nullptr; }
        if (cue.kind == fpi::TraversalCue::WorldEnd) { world.ending = world.command != 0; r.end.Ended(GetTickCount()); PropEnded(manager); PartsEnd(manager); stages.hold.Ended(GetTickCount()); r.applied = cue.serial; }
        // Not admitted: a cue from before this copy was one, or the copy is held. Held by the animation before this one is no reason
        // to drop it: a crank's button press and the pull after it were lost that way.
        else if (!FullPlayerRemoteGameplayAdmitted() && !world.command) { if (GetTickCount() - r.pendingSince > kRetryMs) { r.applied = cue.serial; DeviceBegin(manager, cue.leaf, cue.parent, c.body); } }
        else if (const char* why = WorldStart(c, cue, generation)) {
            world.lastRefusal = why; cannotShow = cue.serial;
            if (GetTickCount() - r.pendingSince > wa::CueWaitMs(cue.leaf, !std::strcmp(why, "own_player_uses_it")) || !std::strcmp(why, "reached_own_player")) { r.applied = cue.serial; ++world.refused; DeviceBegin(manager, cue.leaf, cue.parent, c.body);
                AIMP_WARN("full-player traversal: animation %08X:%08X not started on the copy: %s", cue.leaf, cue.parent, why); }
        } else {
            r.applied = cue.serial; cannotShow = 0; DeviceBegin(manager, cue.leaf, cue.parent, c.body);
            if (world.started <= 12 || !(world.started & 31))
                AIMP_INFO("full-player traversal: animation %08X:%08X started on copy %08X (%s)", cue.leaf, cue.parent, unsigned(c.body),
                    world.processor ? "processor redirected" : "own identity");
        }
    } else if (remote && cue.serial && cue.serial != r.applied) {
        if (cue.serial != r.pending) {
            // The next rung came before this one could start: said too (the log named one rung of a whole ladder).
            // A rest between two rungs of one climb: nothing is lost with it.
            if (r.pending != r.applied && r.lastPendingWhy && !Rests(r.pendingLeaf)) { ++r.refused;
                if (++r.overtaken <= 24 || !(r.overtaken & 31))
                    AIMP_WARN("full-player traversal: cue %u overtaken by cue %u before it could start: %s", unsigned(r.pending), unsigned(cue.serial), r.lastPendingWhy); }
            r.pendingLeaf = cue.leaf; r.pending = cue.serial; r.pendingSince = GetTickCount(); r.lastPendingWhy = nullptr; }
        Instance inst{};
        const bool known = CatalogAt(cue.index, inst);
        const uint32_t composite = known ? inst.composite : 0;
        if (!known) {   // not in this level's table (another level's cue, or level_parity off here)
            r.applied = cue.serial; ++r.refused; r.lastRefusal = "unknown_instance";
            AIMP_WARN("full-player traversal: cue %u index %u is not in this level's table (%u instances)", cue.serial, unsigned(cue.index), CatalogCount());
        }
        // Another composite than the instantiated one: retire it first (next passes).
        else if (r.state == Graph::Ready && r.composite != composite) { if (CatalogAttached(c) && !r.stopping) CatalogStop(); r.state = Graph::Retiring; }
        if (known && (r.state == Graph::Idle || r.state == Graph::Retired) && FullPlayerRemoteGameplayAdmitted()) {
            if (const char* why = CreateGraph(c, composite, generation)) {
                r.reason = why; AIMP_WARN("full-player traversal: %s", why);
                if (r.lease.attempted && !r.lease.failed) { r.state = Graph::Retiring; r.copyBody = 0; } else r.state = Graph::Failed;
            } else { r.state = Graph::Ready; r.reason = "ready"; }
        }
        // Its owner rests now, on the step the copy is still on or rests on already: it goes into that rest by itself, and is not cut short for it.
        const bool restsBySelf = known && r.state == Graph::Ready && Rests(cue.leaf) && r.lastIndex == cue.index && copy && r.copyBody == c.body && !r.stopping && CatalogAttached(c) &&
            (r.lastLeaf == cue.leaf || wa::RestAfter(r.lastLeaf) == cue.leaf) && std::fabs(r.lastPos[1] - cue.matrix[7]) < .3f;
        if (restsBySelf) { r.applied = cue.serial; r.end.Next(); }
        else if (known && r.state == Graph::Ready) {
            if (const char* why = Start(c, cue)) {
                r.lastRefusal = r.lastPendingWhy = why;
                if (GetTickCount() - r.pendingSince > kRetryMs) { r.applied = cue.serial; ++r.refused;
                    AIMP_WARN("full-player traversal: cue %u leaf %08X of %s %u not started: %s", cue.serial, cue.leaf, KindName(composite),
                        unsigned(cue.index), why); }
                else ++r.retries;
            } else {
                r.applied = cue.serial; ++r.started; r.reason = "started"; r.end.Next();
                if (r.started <= 8 || !(r.started & 63))
                    AIMP_INFO("full-player traversal: started leaf %08X of %s %u on copy %08X at (%.2f, %.2f, %.2f)", cue.leaf,
                        KindName(composite), unsigned(cue.index), unsigned(c.body), cue.matrix[3], cue.matrix[7], cue.matrix[11]);
            }
        }
    }
    // A step is over and its owner is still on the ladder: into the rest its script would play, in the same frame.
    if (const uint32_t rest = r.restNext ? wa::RestAfter(r.lastLeaf) : 0; rest && copy && remote && cue.kind == fpi::TraversalCue::Catalog && r.state == Graph::Ready && r.copyBody == c.body && r.command &&
        cue.index == r.lastIndex && !r.stopping && !world.command && !CatalogAttached(c) && !Word(c.body + 0x3570) && !Word(c.body + 0x3574)) {
        fpi::TraversalCue own = cue; own.leaf = rest; std::memcpy(own.matrix, r.lastMatrix, sizeof(own.matrix));
        if (const char* why = Start(c, own)) r.lastRefusal = why;
        else if (++r.ownRests <= 2) AIMP_INFO("full-player traversal: the copy rests on ladder %u by itself after its step (%08X)", unsigned(cue.index), rest);
    }
    if (r.end.Due(GetTickCount()) && copy && CatalogAttached(c) && !r.stopping) CatalogStop();
    if (r.state == Graph::Retiring) RetireStep();
    if (copy) r.actionVt = Word(Word(c.body + 0x36C)); else r.actionVt = 0;
    ReleaseSRWLockExclusive(&lock);
    LeaveCriticalSection(section);
}

void FullPlayerTraversalForget(bool newWorld) {
    if (!image) return;
    openedHere = 0; raised.Clear();
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(image + 0x134EF48);
    EnterCriticalSection(section); AcquireSRWLockExclusive(&lock); laterCount = 0;
    auto& r = receiver;
    const bool own = r.lease.attempted && r.lease.generation == CharacterSpawnGeneration() && r.lease.manager == Word(image + 0x134EF40);
    if (r.state == Graph::Failed || (newWorld && r.lease.attempted && !own)) {
        if (own) ReleaseCommand(); else { r.stopping = false; r.trigger = r.actor = r.command = r.marker = r.branch = 0; }
        if (r.lease.retired || !r.lease.attempted || private_hiding_graph::Abandon(r.lease, "copy's animations")) {
            r.state = r.lease.retired ? Graph::Retired : Graph::Idle; r.reason = "last_friends_graph_forgotten"; r.copyBody = 0; r.request = 0; r.released = false; receiverSpawned = false; }
    }
    ReleaseSRWLockExclusive(&lock); LeaveCriticalSection(section);
}

std::string FullPlayerTraversalJson() {
    AcquireSRWLockShared(&lock);
    const auto s = source; const auto& r = receiver;
    char path[100] = ""; int used = 0;
    for (unsigned i = 0; i < s.lastCount && used >= 0 && used < int(sizeof(path)) - 10; ++i)
        used += std::snprintf(path + used, sizeof(path) - used, "%s%08X", i ? "/" : "", s.lastPath[i]);
    char out[1200];
    std::snprintf(out, sizeof(out),
        "{\"enabled\":%s,\"catalog\":%u,\"catalogLevel\":\"%s\",\"source\":{\"captures\":%u,\"anchored\":%u,\"refreshes\":%u,\"unmatched\":%u,\"noMarker\":%u,\"serial\":%u,\"index\":%u,\"leaf\":\"%08X\","
        "\"pos\":[%.3f,%.3f,%.3f],\"ageMs\":%u,\"lastPath\":\"%s\"},"
        "\"receiver\":{\"state\":\"%s\",\"reason\":\"%s\",\"composite\":\"%08X\",\"applied\":%u,\"started\":%u,\"refused\":%u,"
        "\"retries\":%u,\"stopped\":%u,\"created\":%u,\"retired\":%u,\"outputsDropped\":%u,\"lastLeaf\":\"%08X\",\"lastIndex\":%u,"
        "\"lastRefusal\":\"%s\",\"lastPos\":[%.3f,%.3f,%.3f],\"sinceStartMs\":%u,\"copyAction\":\"%06X\"}}",
        Config::Get().remoteTraversal ? "true" : "false", CatalogCount(), level_scripts::Active() ? active_level::Manifest().level : "",
        s.captures, s.anchored, sourceRefreshes, s.unmatched, s.noMarker, unsigned(s.cue.serial),
        unsigned(s.cue.index), s.cue.leaf, s.cue.matrix[3], s.cue.matrix[7], s.cue.matrix[11],
        s.lastAt ? unsigned(GetTickCount() - s.lastAt) : 0u, path,
        GraphName(r.state), r.reason ? r.reason : "", r.composite, unsigned(r.applied), r.started, r.refused, r.retries, r.stopped, r.created,
        r.retired, r.outputsDropped, r.lastLeaf, r.lastIndex, r.lastRefusal ? r.lastRefusal : "", r.lastPos[0], r.lastPos[1],
        r.lastPos[2], r.lastStartedAt ? unsigned(GetTickCount() - r.lastStartedAt) : 0u,
        r.actionVt && image ? unsigned(r.actionVt - image) & 0xFFFFFFu : 0u);
    std::string text = out;
    char more[1100];
    std::snprintf(more, sizeof(more), ",\"world\":{\"hook\":%s,\"cues\":%u,\"ends\":%u,\"ownedElsewhere\":%u,\"playing\":%s,\"cueKind\":%u,\"cuePair\":\"%08X:%08X\","
        "\"started\":%u,\"stopped\":%u,\"forced\":%u,\"finished\":%u,\"refused\":%u,\"lastRefusal\":\"%s\",\"active\":%s,\"pair\":\"%08X:%08X\",\"redirected\":%s,"
        "\"lever\":\"%s\",\"authoredUpdates\":%u,\"outputsDropped\":%u,\"sinceStartMs\":%u,"
        "\"timeHook\":%s,\"ownTime\":%.3f,\"driven\":%u,\"copyTime\":%.3f,\"ownerTime\":%.3f,\"taken\":%u,\"takenEvents\":%u}}",
        processorHook ? "true" : "false", s.worldCues, s.worldEnds, s.ownedElsewhere, s.playing.active ? "true" : "false", unsigned(s.cue.kind), s.cue.leaf, s.cue.parent,
        world.started, world.stopped, world.forced + receiver.forced, world.finished, world.refused, world.lastRefusal, world.command ? "true" : "false", world.leaf, world.parent,
        world.processor ? "true" : "false", lever.result, world.seen, world.outputsDropped, world.startedAt ? unsigned(GetTickCount() - world.startedAt) : 0u,
        actionHook ? "true" : "false", ownTime.load(), driven.load(), drivenTime.load(), drivenOwner.load(), taken.taken, taken.dropped);
    char props[560];
    std::snprintf(props, sizeof(props), ",\"props\":{\"device\":\"%s\",\"parent\":\"%08X\",\"attaches\":%u,\"detaches\":%u,\"refused\":%u,\"answers\":%u,\"tailsCut\":%u,\"last\":\"%s\",\"ending\":%s,\"unmarked\":%u},\"ownInteraction\":{\"pair\":\"%08X:%08X\",\"freed\":%u,\"idled\":%u,\"late\":%u,\"downed\":%u,\"returned\":%u,\"lost\":%u}",
        prop.hold.device ? prop.hold.device->name : "", prop.hold.parent, prop.attaches, prop.detaches, prop.refused, prop.answers, prop.tailsCut, prop.last ? prop.last : "", prop.hold.endAt ? "true" : "false", PromptMarkLeftOut(), ownInteraction.leaf, ownInteraction.parent, ownFreed, ownIdled, ownLate, ownDowned, prop.returnedDropped.load(), lost.load());
    char parts[900]; const auto heard = FullPlayerAudioWatchedPlays();
    std::snprintf(parts, sizeof(parts), ",\"stages\":{\"device\":\"%s\",\"stage\":%u,\"parent\":\"%08X\",\"part\":\"%08X:%08X\",\"begins\":%u,\"completed\":%u,\"rests\":%u,\"commits\":%u,"
        "\"pulls\":%u,\"lit\":%u,\"refused\":%u,\"writes\":%u,\"shown\":%.3f,\"partTime\":%.3f,\"ownPart\":\"%08X:%08X\",\"ownPartTime\":%.3f,\"ownUse\":\"%08X\",\"ownTakes\":%u,\"ownKept\":%u,\"last\":\"%s\"},"
        "\"sounds\":{\"started\":%u,\"stopped\":%u,\"refused\":%u,\"kept\":%u,\"plays\":%u,\"posted\":%u,\"lastEvent\":\"%08X\",\"last\":\"%s\"}",
        stages.hold.device ? stages.hold.device->name : "", unsigned(stages.hold.stage), stages.hold.parent, stages.part[0], stages.part[1], stages.begins, stages.completed,
        stages.rests, stages.commits, stages.pulls.count, stages.lit, stages.refused, stages.writes, stages.shown, stages.seen, stages.ownPart[0], stages.ownPart[1], stages.ownSeen,
        ownUse.parent, ownTakes, ownKept, stages.last ? stages.last : "", sounds.started, sounds.stopped, sounds.refused, sounds.kept, heard.plays, heard.posted,
        heard.lastEvent, sounds.last);
    char boxes[760];
    std::snprintf(boxes, sizeof(boxes), ",\"openings\":{\"part\":\"%08X:%08X\",\"partTime\":%.3f,\"open\":%d,\"ownPart\":\"%08X:%08X\",\"ownPartTime\":%.3f,\"ownOpen\":%d,\"started\":%u,\"already\":%u,\"ownOpens\":%u,\"switched\":%u,"
        "\"refused\":%u,\"heard\":%u,\"last\":\"%s\"},"
        "\"parts\":{\"device\":\"%s\",\"begins\":%u,\"over\":%u,\"own\":%u,\"done\":%u,\"refused\":%u,\"last\":\"%s\"}", openings.part[0], openings.part[1], openings.seen, openings.isOpen, openings.own[0], openings.own[1], openings.ownSeen, openings.ownIsOpen, openings.started, openings.already,
        openings.ownOpens, openings.switched, openings.refused, openings.heard, openings.last, cueParts.lastName, cueParts.begins, cueParts.over, cueParts.own, cueParts.done, cueParts.refused, cueParts.last);
    std::string looked = ",\"watch\":["; for (unsigned i = 0; i < watched.count; ++i) { char one[24]; std::snprintf(one, sizeof(one), "%s%.3f", i ? "," : "", std::isfinite(watched.seen[i]) ? watched.seen[i] : -3.f); looked += one; } looked += "]";
    ReleaseSRWLockShared(&lock);
    if (!text.empty() && text.back() == '}') { text.pop_back(); text += more; }
    if (!text.empty() && text.back() == '}') { text.pop_back(); text += props; text += parts; text += boxes; text += looked; text += "}"; }
    return text;
}
}  // namespace aimp
