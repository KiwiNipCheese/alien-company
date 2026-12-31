#pragma once
#include <atomic>
#include <cstdint>

// What stays species-specific in generic NPC sync, keyed by the engine's own
// character kind (Character+64 -> record+30 spec, +4; the value 3CBF40 picks the
// network proxy class from). Everything not listed here is common to every
// Character: one factory and constructor (vtable EF5D80), the generic CATHODE
// Character entity B360341C, the script-pair identity, the per-character
// ownership byte spec+1F, the activity manager and the evaluated-pose path.
namespace aimp::npc_kind {

enum : uint32_t { Player = 0, Alien = 1, Android = 2, HeavyAndroid = 7 };
constexpr uint32_t MaxKind = 9;   // 3CBF40 maps kinds 0..9 to proxy classes

// Replica drive envelope (npc_replica_native.cpp), in metres and metres per
// authority second. A Joe or a human walks; the Alien sprints, drops out of
// vents and crosses the backstage network, so its replica follows the host's
// body wherever it goes (a controller reset is the only way to follow a vent
// or ceiling transition) and its steering keeps up with a running Alien.
struct Drive {
    float maxSpeed = 3.0f;             // steering feed-forward + feedback cap
    float maxSampleSpeed = 4.0f;       // a faster host step is a discontinuity, not velocity
    float followCorrection = 8.0f;     // largest baseline correction once following
    float verticalCorrection = .75f;   // largest vertical difference a correction may bridge
    uint32_t correctionCooldownMs = 1000;
    // Host-driven show/hide: the replica's native hidden state (Character+2D9/
    // +2DA through 38B140, and the hidden-idle action 77 left through 3C0220 +
    // 25BDD0) follows the host body's. The Alien spawns backstage (hidden) and
    // hides for vent travel through its own (stopped) behaviour tree.
    bool visibility = false;
    // A controller reset that lands off its target (a vent exit's animated root
    // is not a reachable floor point) is accepted as the new baseline and
    // corrected again, instead of retiring the replica drive.
    bool landingTolerant = false;
    // Before a replicated paired begin the replica is reset onto the host's
    // latest sample (once, outside the correction cooldown) and shown if it is
    // still hidden. A sprinting attacker starts its grab metres ahead of its
    // lagging replica (the Alien: ~300-400 ms behind at up to 6 m/s); a Joe
    // walks into its grabs and keeps the plain hold.
    bool alignPairedBegin = false;
};

struct Traits {
    const char* name = "unsupported";
    // Bound by the pair binder, held passive on a client, carried by the
    // continuous state stream. Players have their own channel.
    bool generic = false;
    // Host paired grab replication (attacker EAE1B8 / victim EAE278 descriptor
    // tables, npc_paired_native.cpp). Other kinds never start a replica grab.
    // The victim's struggle/mash (clone_struggle) and the Android eyes ride on
    // this grab and on the Android's own rig; they need no switch of their own.
    bool pairedAttacker = false;
    // The replica's paired begin waives the selector eligibility bits that only
    // its own (stopped) behaviour tree computes (select 2D63D0).
    bool waiveEligibility = false;
    Drive drive{};
};

// The Alien's envelope: the legacy Alien receiver's admission bound
// (12 m/s horizontal, alien_replica_native.cpp) and an unbounded relocation:
// vents, ceilings and backstage moves are followed by a controller reset.
constexpr Drive AlienDrive{12.0f, 12.0f, 1.0e6f, 1.0e6f, 500, true, true, true};

constexpr Traits For(uint32_t kind)
{
    if (kind == Player) return {"player", false, false, false, {}};
    // The Alien: generic. Held passive (spec+1F) its behaviour tree
    // never runs, so no local hunt, vent entry, despawn (ActionDespawn ->
    // event 100061) or attack starts on a client; the host's lifecycle, motion
    // and pose stream drive the replica. Its grab (attacker EAE5D0, victim
    // EAE690, selector ECC330 refreshed by 310C60) is replicated
    // like a Joe's; the held replica's selector refresh may disagree
    // with the host's choice, so the begin waives eligibility.
    if (kind == Alien) return {"alien", true, true, true, AlienDrive};
    if (kind == Android) return {"android", true, true, true, {}};
    // 3CBF40 kinds 3..9 (proxy EF5A90, EF5C70, EF5C10): the human archetypes
    // (Worker_NPC*, Riot/Grunt NPCs, named custom characters). Armed humans'
    // weapon logic is local-only behind spec+1F, so a passive replica never
    // fires; shots are an event, not continuous state (not replicated yet).
    if (kind == 3) return {"human", true, false, false, {}};
    // The heavy Android: the same attack table, actions and selector as the Joe's (npc_paired_descriptor.h Android). Without this its grab of the
    // friend was never sent, nor said in the log. ENG_REACTORCORE, TECH_MUTHRCORE, SCI_HOSPITALLOWER, HAB_CORPORATEPENT, TECH_COMMS (mission 16).
    if (kind == HeavyAndroid) return {"heavy_android", true, true, true, {}};
    if (kind <= MaxKind) return {"npc", true, false, false, {}};
    return {};
}

constexpr bool Generic(uint32_t kind) { return For(kind).generic; }
constexpr const char* Name(uint32_t kind) { return For(kind).name; }
// People and Joes run (one was set down 4 to 6 m further once a second and stood in between). With 3 m/s, and a faster step of the
// host's thrown away as a jump, a replica could only follow a walk. [net] npc_run_speed; 3 is the old envelope. The Alien's is its own.
inline std::atomic<float> runSpeed{3.0f};
inline Drive DriveOf(uint32_t kind) {
    Drive d = For(kind).drive;
    const float run = runSpeed.load(std::memory_order_relaxed);
    if (kind != Alien && Generic(kind) && run > d.maxSpeed) { d.maxSpeed = d.maxSampleSpeed = run; d.correctionCooldownMs = 500; }
    return d;
}

// Pose binding template key on the wire (npc_pose_wire): the kind itself, so a
// Joe keeps the historic value 2 and the Alien 1.
constexpr uint64_t PoseTemplate(uint32_t kind) { return kind <= MaxKind ? uint64_t(kind) : 0; }
constexpr bool ValidPoseTemplate(uint64_t key) { return key >= 1 && key <= MaxKind; }

} // namespace aimp::npc_kind
