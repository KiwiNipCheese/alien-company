#pragma once
#include <cstdint>
#include <string>

// The partner's items were drawn over walls, doors and tables (as in the first person).
//
// The game has two models of most items: weapons\<item>\base for a player's own hands and base_tp for the floor and the crew. The shaders of
// the first have the feature NO_CLIP, so that the own weapon does not reach into a wall: the depth pass marks their pixels in the stencil
// (bit 4, the material's variant +10), they are drawn where the mark is, and everything of the world only where it is not. The copy is a
// player and its items are the first model: as soon as one part of an item was in sight, all of it covered what stood in front of it.
// (One hidden as a whole is not drawn at all.) They also name the hands' projection, SecondaryViewProj; it was the world's in every dump.
//
// A renderable instance (+38, +3C) names a row of elements {mesh, material}, and the row belongs to the level: both players' revolvers share
// it. So the copy's instances get rows of their own, with copies of the materials that name the same shader without that feature. The model
// stays (it is the one whose cylinder and hammer move), its light and shadows are a thing's of the world, and no instance of the own player
// is touched. The device's tool in the copy's hand is one entity for both players: its row goes back the moment the partner lets go of it.
//
// A material's index (+B8) names two more things: the bucket it is drawn in, one byte a material (31 is the first-person pass, no material of
// the world is in it), and its fixed constant buffers. A copy with the old index stayed in that pass and was a ghost. So it gets the index of
// a material in the twin's bucket that has no fixed constants: the engine then uploads the copy's own at the bind (5A9EF0), as it does there.
//
// Most such shaders are loaded as twins, for base_tp or something else. Where a level has none, the record is copied with the depth state (and
// the vertex shader, if known) that the level's own pairs name for the same first-person one.
namespace aimp {
namespace item_look {
constexpr uint64_t kNoClip = 1ull << 57;        // of the environment shader's features
constexpr uint64_t kNoClipPasses = 1ull << 53;  // of its requirements: the other passes (depth, motion) choose their shader by it
constexpr uint16_t kEnvironment = 0x11, kNone = 0xFFFF;
constexpr unsigned kRouteApart = 2;             // requirements that may differ where no loaded shader has the same ones
struct Shader {
    uint64_t features = 0, requirements = 0; uint16_t kind = 0, vertex = kNone, pixel = kNone, depth = kNone;      // depth: the fixed depth and stencil state
    uint32_t material = 0;      // one of the level's materials that uses it: it knows the variants for the other passes
};
inline bool NoClip(const Shader& s) { return s.kind == kEnvironment && (s.features & kNoClip) && (s.requirements & kNoClipPasses); }
inline unsigned Apart(uint64_t a, uint64_t b) { unsigned n = 0; for (auto x = a ^ b; x; x &= x - 1) ++n; return n; }
// The same shader for a thing of the world.
inline int Twin(const Shader* all, unsigned count, const Shader& s) {
    for (unsigned i = 0; i < count; ++i) { const auto& o = all[i];
        if (o.kind == s.kind && o.features == (s.features & ~kNoClip) && o.requirements == (s.requirements & ~kNoClipPasses) && o.pixel == s.pixel) return int(i); }
    return -1;
}
struct Choice {
    int twin = -1;              // the record to use; -1: a copy of its own record with `vertex` and `depth`
    int route = -1;             // the shader whose index and variants the other passes get
    uint16_t vertex = kNone, depth = kNone;
    bool Found() const { return route >= 0 && (twin >= 0 || depth != kNone); }
};
inline Choice Choose(const Shader* all, unsigned count, unsigned index) {
    Choice c; if (index >= count || !NoClip(all[index])) return c;
    const auto& s = all[index]; c.twin = Twin(all, count, s);
    if (c.twin >= 0 && all[c.twin].material) { c.route = c.twin; return c; }
    unsigned best = ~0u;
    for (unsigned i = 0; i < count; ++i) { const auto& o = all[i];
        if (o.kind != kEnvironment || (o.features & kNoClip) || (o.requirements & kNoClipPasses) || !o.material) continue;
        const auto apart = Apart(o.requirements, s.requirements & ~kNoClipPasses); if (apart > kRouteApart) continue;
        const auto score = apart * 100 + Apart(o.features, s.features & ~kNoClip);
        if (score < best) { best = score; c.route = int(i); } }
    if (c.twin >= 0) return c;
    c.vertex = s.vertex;
    for (unsigned i = 0; i < count && (c.vertex == s.vertex || c.depth == kNone); ++i) {
        if (!NoClip(all[i]) || (all[i].vertex != s.vertex && all[i].depth != s.depth)) continue;
        const int t = Twin(all, count, all[i]); if (t < 0) continue;
        if (all[i].vertex == s.vertex) c.vertex = all[t].vertex;
        if (all[i].depth == s.depth && c.depth == kNone) c.depth = all[t].depth;
    }
    return c;
}
}
// Every frame, inside the script section (door_trace.cpp).
void CopyItemLookPhase(uintptr_t base, void* manager, unsigned mode);
std::string CopyItemLookJson();
void CopyItemLookTwin(bool on);     // twin only: off = the copy's items as they were
}
