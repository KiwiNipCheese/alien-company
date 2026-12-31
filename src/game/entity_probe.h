#pragma once
#include <cstdint>

namespace aimp {

// ---------------------------------------------------------------------------
// Find the player entity in the game's memory, by looking for its position.
//
// We already lift the camera's world position out of CbDefaultXSC every frame,
// which makes this far easier than it sounds: somewhere in the process there is
// a float3 that tracks that position, and it belongs to the player. Rather than
// reverse-engineering the entity system top-down, we search bottom-up for the
// one value we already know, then work outwards from the address.
//
// How it narrows down
// -------------------
// One snapshot is not enough -- at any instant thousands of float triples sit
// near the camera by coincidence (other entities in the room, cached copies,
// render state, physics scratch). So the probe is iterative:
//
//   press 1  scan all committed read/write memory, keep every float3 within a
//            few metres of the camera
//   move, press again
//            re-read each candidate and keep only those that MOVED BY THE SAME
//            DELTA the camera did
//
// Coincidences do not survive that test. Two or three refinements from
// different parts of a room should leave a handful of addresses, all of them
// inside the player object or something that mirrors it.
//
// What it is for
// --------------
// The player entity is the interesting one, not an NPC. Alien: Isolation
// special-cases the player throughout -- the alien's perception of lockers,
// hiding under tables, how it is attacked at all -- so a second player cloned
// from it starts with the right behaviour, where a puppeted Working Joe would
// be treated as furniture by the very systems that matter.
// ---------------------------------------------------------------------------

// Toggle: first press scans, later presses refine against the movement since
// the last press.
void EntityProbeStep();

// Runs on the render thread once armed, using the camera pose for that frame.
void EntityProbeTick(const float pos[3]);

// Dump the surviving candidates with their surrounding memory, so the object
// they belong to can be recognised.
void EntityProbeReport();

// Throw away all candidates and start over.
void EntityProbeReset();

// ---------------------------------------------------------------------------
// Enumerate every character in the level.
//
// The position search identified CATHODE's character class by its vtable
// (AI.exe+0xEF5D80 -- its methods reference 'Character', 'LOGIC_CHARACTER',
// 'm_sense_set', 'nav_mesh_bits_last_update'). Knowing that, we no longer have
// to hunt for positions at all: every object whose first word is that vtable
// IS a character, so one sweep finds the player and every NPC at once, with
// their transforms.
//
// That is the entity list, obtained without reverse-engineering the entity
// system -- and it is what a second player has to be built alongside.
// ---------------------------------------------------------------------------
void EntityListStep();
void EntityListTick(const float playerPos[3]);

// ---------------------------------------------------------------------------
// Map the character pool.
//
// The enumeration showed the live characters sitting at a perfectly uniform
// stride of 0x42D0 bytes, with the player lowest. That is not five separate
// allocations -- it is an array of fixed-size character slots. A free slot is
// allocator-owned and must never be claimed by copying bytes into it; the
// useful question is which engine path constructs and registers a Character
// there.
//
// This walks the array outwards from the player and reports every slot,
// including the ones that are not live, so we learn the pool's capacity and
// how a free slot differs from an occupied one.
// ---------------------------------------------------------------------------
void EntityPoolStep();
void EntityPoolTick(const float playerPos[3]);

// Watch the first word of a zeroed slot beside the player's Character. When
// level streaming constructs a new Character there, the hardware breakpoint
// reveals the constructor/factory path that must be called to create a remote
// avatar safely. This is observational; it never claims or writes the slot.
void EntitySpawnWatchStep();
void EntitySpawnWatchTick(const float playerPos[3]);

// ---------------------------------------------------------------------------
// The first write: teleport an NPC.
//
// Everything up to here only observed. This asks the one question that decides
// whether puppeting a character is possible at all: is the transform at +0x470
// authoritative, or a copy that something upstream rewrites every frame?
//
// Writing and watching answers it directly. If the value holds and the NPC
// appears where we put it, the field drives the character. If it reverts within
// a frame or two, physics or the animation system owns the position and we are
// writing to an output, not an input -- which would mean puppeting has to hook
// whatever produces it instead.
//
// Deliberately aimed at an NPC rather than the player: if it goes wrong, it
// costs one wandering character rather than the session.
// ---------------------------------------------------------------------------
void EntityMoveStep();

// Arm a hardware write breakpoint on the nearest NPC's transform, to find the
// code that actually drives it.
void EntityWatchStep();

// ---------------------------------------------------------------------------
// What makes a Character "the player"?
//
// If the game can be persuaded to treat a second Character as a player, then
// animation, AI perception, hiding, physics and everything else come for free,
// and replication reduces to driving that character. So the question worth
// answering is not how to build a player, but which field the game's systems
// look at to decide that a character IS one.
//
// The player and the NPCs are the same class, same size (0x42D0), sitting in
// the same arena -- so the discriminator is a field whose value differs. Simply
// diffing player against one NPC yields thousands of differences (position,
// animation state, health, timers), which is useless.
//
// The filter that makes it tractable: compare against SEVERAL NPCs at once and
// keep only the offsets where every NPC agrees with every other NPC and the
// player disagrees with all of them. A per-instance value cannot survive that,
// because NPCs differ from each other too. What survives is a field that is
// constant for "is an NPC" and different for "is the player" -- which is the
// definition of the thing we are looking for.
// ---------------------------------------------------------------------------
void EntityDiffStep();
void EntityDiffTick(const float playerPos[3]);

// ---------------------------------------------------------------------------
// Set a field on the nearest NPC, and put it back.
//
// The diff says the player is the same class as an NPC with a type of 1 rather
// than 2, and with no AI brain pointer at +0x3B8. If that is really all the
// distinction amounts to, then writing those fields on an NPC should make the
// game's systems treat it as a player -- which is the whole question, because
// if the alien and the other characters cope with two, replication reduces to
// driving one character and every hard problem solves itself.
//
// Driven from the ini rather than hardcoded, because the candidate list is
// several offsets long and each one is a guess worth testing separately. F7
// reloads, so a whole afternoon of experiments needs no rebuild.
//
// Every write records what was there before, and pressing again restores it --
// so a wrong guess costs one confused NPC rather than a reload.
// ---------------------------------------------------------------------------
void EntityPokeStep();
void EntityPokeTick(const float playerPos[3]);

// ---------------------------------------------------------------------------
// Show every character in the level, live.
//
// All the entity work so far has been blind: the log says an NPC is 31 metres
// away and there is no way to know which direction that is, or whether poking a
// field did anything to them. Since we can already enumerate characters and
// already draw lit, occluded figures in the world, the fix is to connect the
// two -- every live Character gets fed to the renderer as a marker, so
// experiments become something you can watch instead of infer.
//
// The scan is done once and the addresses cached; positions are then read each
// frame, which costs nothing. A character that is freed simply stops reading
// back and drops out.
// ---------------------------------------------------------------------------
// Print every readable numeric field of the nearest character, to hunt for
// things the diff cannot find (health, stamina) because they vary per instance.
void EntityDumpFieldsStep();

// ---------------------------------------------------------------------------
// Who points at the player?
//
// Three separate fields on the character object now write cleanly, hold their
// new value, and change nothing: the type enum, the archetype id, and the
// static pointer at +0x3B8. That is a pattern, and it says being the player is
// probably not a property of the object at all.
//
// The alternative is that the engine keeps a pointer to the player somewhere
// global, and every system that cares asks "is this character THAT one?" by
// address. If so, a second player is a much harder problem -- a singleton
// pointer names exactly one character, and every comparison against it would
// have to be found and changed.
//
// Testing it is direct: we know the player's address, so scan for anything
// holding that value. A hit inside AI.exe's own data section is a global
// variable, which is what a singleton looks like. Hits on the heap are other
// objects holding a reference, which is normal and expected.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Hold a character at the player's position, every frame.
//
// A single write to +0x470 is undone before the next frame, because physics
// publishes into it afterwards. That does not necessarily mean the field is
// useless -- it means we lose a race we only entered once. Writing it every
// frame turns the question into "who writes last", which is a different and
// much more winnable question.
//
// If a continuously dragged character stays put, that is a crude but real form
// of puppeting, and enough to replicate a position over the network. If it
// judders between two places, we are writing at the wrong point in the frame
// and need to move the write. If it ignores us entirely, physics owns the
// character completely and the transform is genuinely just an output.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// What classes have a position near me?
//
// The class we identified (AI.exe+0xEF5D80) turns out to capture only a
// minority of characters: Samuels was not in it, the alien was not in it, and
// neither are the Working Joes. So it is a subtype, not the general character
// class, and every conclusion drawn from poking its instances applies to
// whatever that subtype is rather than to characters in general.
//
// Finding the right class needs a different question. Instead of "where is a
// value that tracks the player" -- which by construction only finds the player
// -- ask "what OBJECTS have a position near me". Any character standing in the
// room qualifies, whatever its class. Grouping the hits by the vtable in front
// of them names every class present, and the one with an instance a couple of
// metres away, right where a Joe is standing, is the class we actually want.
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// Watch an NPC's AI blackboard change.
//
// Six fields poked on the character object did nothing, and the sub-object dump
// explains why: we were poking the wrong layer. "Do I have a target", "has a
// sense been activated", "what am I motivated by" are not fields on the
// character -- they are entries in an AI BLACKBOARD hanging off it at +0x3154,
// written by the sense system and read by behaviour trees. A type tag on the
// character is not something the alien ever reads.
//
// So instead of poking and squinting at idle animations, watch the blackboard:
// snapshot it, re-read it a few times a second, and report what CHANGED. That
// turns "does it perceive this" from a guess into a measurement -- walk in and
// out of a Working Joe's view and the entries that flip are its perception of
// you, named and located.
//
// Which is the instrument the whole second-player question needed: if we can
// see what the sense system writes about the player, we can see whether it ever
// writes the same about anything else.
// ---------------------------------------------------------------------------
void EntityBlackboardToggle();
void EntityBlackboardTick(const float playerPos[3]);

void EntityNearbyStep();
void EntityNearbyTick(const float playerPos[3]);

void EntityDragToggle();
void EntityDragTick(const float playerPos[3]);
bool EntityDragActive();

// Your own Character's transform, if the tracker has identified it. Feet
// height for placing something on the same floor.
bool EntityPlayerCharacterPosition(float out[3]);

void EntityRefsStep();
void EntityRefsTick(const float playerPos[3]);

void EntityTrackScan();     // request a timed bounded native-registry marker report
void EntityTrackTick(const float playerPos[3]);
void EntityMoveTick(const float playerPos[3], float playerYaw);

// Write "addr name x y z" lines for every live character into `buf`, so a
// palette dump can be matched against who was standing where. Returns count.
int EntitySnapshot(const float playerPos[3], char* buf, int cap);

} // namespace aimp
