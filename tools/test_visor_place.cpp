// game/visor_place.h: the partner's helmet glass at the torso bone as drawn.
#undef NDEBUG
#include "game/visor_place.h"
#include <cassert>
#include <cstdio>
using namespace aimp;
static bool Near(float a, float b) { return std::fabs(a - b) < 0.001f; }
int main() {
    const float none[3] = {0, 0, 0}, still[4] = {0, 0, 0, 1}, t[3] = {0.1f, 1.4f, 0.2f}; float out[12];
    const float here[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 5, 6, 7, 1};
    assert(visor_place::At(t, still, here, none, out));
    assert(Near(out[3], 5.1f) && Near(out[7], 7.4f) && Near(out[11], 7.2f) && Near(out[0], 1) && Near(out[5], 1) && Near(out[10], 1) && Near(out[1], 0));
    const float right[16] = {0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 5, 6, 7, 1};      // the body turned by 90 degrees: its forward is world x
    assert(visor_place::At(t, still, right, none, out) && Near(out[3], 5.2f) && Near(out[11], 6.9f) && Near(out[2], 1) && Near(out[8], -1));
    const float half = std::sqrt(0.5f), roll[4] = {0, 0, half, half};               // the bone turned by 90 degrees about z: its x is up
    assert(visor_place::At(t, roll, here, none, out) && Near(out[4], 1) && Near(out[1], -1) && Near(out[10], 1));
    const float glide[3] = {0.5f, 0, -0.5f};
    assert(visor_place::At(t, roll, here, glide, out) && Near(out[3], 5.6f) && Near(out[11], 6.7f));
    const float flat[16] = {}, nan[3] = {NAN, 0, 0};
    assert(!visor_place::At(t, still, flat, none, out) && !visor_place::At(nan, still, here, none, out));
    // On the chest bone at rest (SPACESUIT_TAYLOR bone 16, x up, z to the front) the glass, 0.19 to 0.47 m over the bone and 0.24 m before it, is upright in the helmet.
    const float h = std::sqrt(0.5f); float up[4], v[3];
    const float bones_[2][4] = {{0, 0, 0, 1}, {0, 0, h, h}};
    for (const auto& bone : bones_) {
        visor_place::OnChest(bone, up); assert(Near(up[0] * up[0] + up[1] * up[1] + up[2] * up[2] + up[3] * up[3], 1));
        const float axis[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, want[3][3] = {{0, 1, 0}, {1, 0, 0}, {0, 0, -1}};
        for (int k = 0; k < 3; ++k) { float own[3], turned[3]; visor_place::Turn(up, axis[k], own); visor_place::Turn(bone, want[k], turned); for (int j = 0; j < 3; ++j) assert(Near(own[j], turned[j])); }
    }
    (void)v;
    // SPACESUIT_TAYLOR at rest, facing +z: chest and head joint. Closed: a hand's breadth; laid along the bone as it was at first: beside the shoulder.
    { const float chest[3] = {0, 1.397f, -0.036f}, head[3] = {0, 1.633f, 0.013f}, rest[4] = {0.5f, 0.5f, 0.5f, 0.5f}; float best = 9;
      const float turns[4][4] = {{0.5f, 0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f, -0.5f}, {-0.5f, 0.5f, 0.5f, 0.5f}, {0.5f, -0.5f, 0.5f, 0.5f}}; (void)rest;
      for (const auto& bone : turns) { float x[3], z[3]; const float ex[3] = {1, 0, 0}, ez[3] = {0, 0, 1}; visor_place::Turn(bone, ex, x); visor_place::Turn(bone, ez, z);
          if (x[1] > 0.99f && z[2] > 0.99f) { visor_place::OnChest(bone, up); best = visor_place::FromHead(chest, up, head); } }
      const float up90[4] = {0, 0, h, h}; visor_place::OnChest(up90, up); best = best > 8 ? visor_place::FromHead(chest, up, head) : best; assert(best > 0.05f && best < 0.16f);
      assert(visor_place::FromHead(chest, up90, head) > 0.3f); }
    std::puts("visor place ok"); return 0;
}
