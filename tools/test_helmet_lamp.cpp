// game/helmet_lamp.h: where the lamp of the partner's space suit is and where it shines.
#undef NDEBUG
#include "game/helmet_lamp.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace aimp;
static bool Near(float a, float b) { return std::fabs(a - b) < 0.002f; }
int main() {
    const float eye[3] = {10.f, 1.6f, -4.f}; float at[3], dir[3];
    const float ahead[3] = {0.f, 0.f, 1.f};
    assert(helmet_lamp::Place(eye, ahead, at, dir));
    assert(Near(at[0], 10.f) && Near(at[1], 1.84f) && Near(at[2], -3.66f));
    assert(Near(dir[0], 0.f) && Near(dir[1], -std::sin(0.26f)) && Near(dir[2], std::cos(0.26f)));
    const float up[3] = {0.6f, 0.8f, 0.f};                       // looks up: the lamp too, a little less
    assert(helmet_lamp::Place(eye, up, at, dir) && dir[1] > 0.55f && dir[1] < 0.8f && dir[0] > 0.6f && Near(at[0], 10.34f));
    for (const float y : {-0.95f, -0.999f}) {                    // at its own feet: never backwards into the body
        const float down[3] = {std::sqrt(1 - y * y), y, 0.f};
        assert(helmet_lamp::Place(eye, down, at, dir) && dir[0] > 0.f && dir[1] > -0.94f && Near(at[0], 10.34f));
    }
    const float straight[3] = {0.f, -1.f, 0.f}, none[3] = {0.f, 0.f, 0.f}, broken[3] = {NAN, 0.f, 1.f};
    assert(helmet_lamp::Place(eye, straight, at, dir) && Near(dir[1], -1.f) && Near(at[0], 10.f));
    assert(!helmet_lamp::Place(eye, none, at, dir) && !helmet_lamp::Place(eye, broken, at, dir));
    for (float yaw = 0.f; yaw < 6.3f; yaw += 0.3f) {             // one length, one place, wherever it turns
        const float look[3] = {2.f * std::sin(yaw), 0.4f, 2.f * std::cos(yaw)};
        assert(helmet_lamp::Place(eye, look, at, dir) && Near(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2], 1.f));
        assert(Near(std::hypot(at[0] - eye[0], at[2] - eye[2]), helmet_lamp::kForward));
    }
    std::puts("helmet lamp ok"); return 0;
}
