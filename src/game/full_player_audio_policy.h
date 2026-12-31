#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include "game/full_player_audio_events.h"

// How the other player's native copy sounds on this PC (full_player_audio.cpp).
// Pure policy and layout: no native calls, unit-tested offline.
//
// Retail AI.exe SHA256 dde66521..., RVAs (preferred VA = RVA + 00400000):
//   391030  sound component constructor (component = body+11A0, ret 4). Picks the
//           Character_Type table index: 1 (PLAYER2) when spec+1C && !spec+1F and the
//           character data (body+1154)+254 is 0, else that data value (0 = PLAYER1).
//           Stores the table pair (name, Wwise id) at +108/+10C, creates HEAD +180 and
//           BODY +184 (BREATH +188 and UNOCCLUDED +18C for kind 1 only), +190 =
//           GetIDFromString("Character_Type"), +194 = +10C, then SetSwitch 455D40 on
//           each object. The copy is built while its spec+1F is still 1 (copied
//           user id at factory time), so it gets PLAYER1: every player sound 2D.
//   2B5940  table read: 123D440 + 16*index = {name, id}, filled at sound init by
//           2C24A0 -> 457340 (name pointer, GetIDFromString(name)); entry 1 =
//           "PLAYER2" (string at RVA EB43B0). 82C320 = GetIDFromString:
//           lowercase, FNV-1 32.
//   39FA90  footstep post: dialogue event FOOTSTEPS with argument +108/+10C. With
//           PLAYER2 the bank tree resolves to the wildcard (NPC) branch, 3D.
//   456580  every event post (this = [[12B1758]+C0], record, params, object,
//           flags, bool; ret 14; returns the playing id, 0 when nothing posted).
//   455D40  SetSwitch(object, group, state) (same this; ret C).
namespace aimp::full_player_audio {

constexpr uint32_t WwiseId(const char* text) {
    uint32_t h = 0x811C9DC5u;
    for (; *text; ++text) {
        const char c = (*text >= 'A' && *text <= 'Z') ? char(*text - 'A' + 'a') : *text;
        h = (h * 0x01000193u) ^ uint8_t(c);
    }
    return h;
}
constexpr uint32_t CharacterTypeGroup = WwiseId("Character_Type");
constexpr uint32_t Player1 = WwiseId("PLAYER1");
constexpr uint32_t Player2 = WwiseId("PLAYER2");

// Sound component (391030) layout.
constexpr uintptr_t ComponentOffset = 0x11A0;
constexpr uintptr_t TypeName = 0x108, TypeId = 0x10C, Objects = 0x180, Group = 0x190, State = 0x194;
constexpr unsigned ObjectCount = 4;   // HEAD, BODY, BREATH, UNOCCLUDED
// The Character_Type table entry the engine itself gives a player it does not own.
constexpr uintptr_t TableEntry1Name = 0x123D450, TableEntry1Id = 0x123D454, Player2NameString = 0xEB43B0;

inline bool EventAllowed(uint32_t eventId) {
    return eventId && std::binary_search(std::begin(full_player_audio_events::Allowed),
                                         std::end(full_player_audio_events::Allowed), eventId);
}
// Sound entities of the copy's private weapon graphs post on their own sound object,
// switched to Security_Guard by the script (FilterIsLocalPlayer fails for the copy):
// what an armed NPC plays passes, the player's 2D-only foley and mix setters do not.
inline bool EquipmentEventAllowed(uint32_t eventId) {
    return eventId && std::binary_search(std::begin(full_player_audio_events::EquipmentAllowed),
                                         std::end(full_player_audio_events::EquipmentAllowed), eventId);
}

enum class Verdict : uint8_t {
    NotCopy = 0,             // not the copy's object, not one of its private graphs: untouched
    Allowed,                 // 3D or object-scoped (generated table)
    BlockedEvent,            // 2D, unpositioned, music, or global mix action
    BlockedNotPositional,    // the copy's objects still carry PLAYER1: everything would be 2D
    BlockedPrivateGraph,     // a Sound entity of the copy's private hiding graphs
    BlockedEquipmentEvent,   // a weapon-graph Sound entity: 2D-only player foley or a mix setter
};
inline const char* VerdictName(Verdict v) {
    switch (v) {
    case Verdict::Allowed: return "allowed";
    case Verdict::BlockedEvent: return "blocked_event";
    case Verdict::BlockedNotPositional: return "blocked_not_positional";
    case Verdict::BlockedPrivateGraph: return "blocked_private_graph";
    case Verdict::BlockedEquipmentEvent: return "blocked_equipment_event";
    default: return "not_copy";
    }
}
enum class EntityContext : uint8_t { None = 0, PrivateGraph, Equipment };
struct PostContext {
    int object = -1;                            // index of the copy's sound object (0..3), -1 otherwise
    EntityContext entity = EntityContext::None; // a copy-owned CATHODE Sound entity is posting
    bool positional = false;                    // PLAYER2 applied to every live object of the copy
};
// The private hiding graphs (receiver and hiding kill) are the copy's own player
// logic (breath holding, locker mix, shot-while-hidden stings): all of it is the
// partner's own HUD-like audio, never positional. Its weapon graphs keep what an
// NPC would play. The copy's objects take only the generated allowlist, and only
// once they carry PLAYER2.
inline Verdict Decide(const PostContext& c, uint32_t eventId) {
    if (c.entity == EntityContext::PrivateGraph) return Verdict::BlockedPrivateGraph;
    if (c.entity == EntityContext::Equipment)
        return EquipmentEventAllowed(eventId) ? Verdict::Allowed : Verdict::BlockedEquipmentEvent;
    if (c.object < 0) return Verdict::NotCopy;
    if (!c.positional) return Verdict::BlockedNotPositional;
    return EventAllowed(eventId) ? Verdict::Allowed : Verdict::BlockedEvent;
}

// The PLAYER2 rewrite of one freshly built component, decided from its words.
struct ComponentWords {
    uint32_t owner = 0, typeName = 0, typeId = 0, group = 0, state = 0;
    uint32_t objects[ObjectCount]{};
};
struct TablePair { uint32_t name = 0, id = 0; };
enum class TypePlan : uint8_t { Apply, AlreadyPlayer2, Refuse };
struct TypeDecision { TypePlan plan = TypePlan::Refuse; const char* reason = ""; };
// body: the copy; image: loaded base; entry1: the live table entry 1 (123D450/454).
inline TypeDecision PlanPlayer2(const ComponentWords& w, uint32_t body, uint32_t image, TablePair entry1) {
    if (!body || w.owner != body) return {TypePlan::Refuse, "component_owner_mismatch"};
    if (w.group != CharacterTypeGroup) return {TypePlan::Refuse, "character_type_group_unset"};
    if (entry1.name != image + Player2NameString || entry1.id != Player2)
        return {TypePlan::Refuse, "player2_table_entry_unset"};
    if (!w.objects[0] && !w.objects[1]) return {TypePlan::Refuse, "no_sound_objects"};
    if (w.typeId == Player2 && w.state == Player2 && w.typeName == entry1.name)
        return {TypePlan::AlreadyPlayer2, "already_player2"};
    if (w.typeId != Player1 || w.state != Player1) return {TypePlan::Refuse, "unexpected_character_type"};
    return {TypePlan::Apply, "player1_at_factory"};
}

// SoundSetRTPC writes the listener-wide RTPC when it has no sound object (+20 of its
// interface is the object handle, 0AE360 -> 455810(pair, value, object)).
inline bool RtpcIsGlobal(uint32_t soundObject) { return soundObject == 0; }

}
