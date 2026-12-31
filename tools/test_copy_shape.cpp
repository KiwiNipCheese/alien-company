// The partner's crouched body is as narrow as its owner's (src/game/copy_shape.h).
#include "game/copy_shape.h"
#include <cassert>
#include <cstdio>
int main() {
    using namespace aimp::copy_shape;
    assert(For(kRemoteCrouched, true, true) == kOwnCrouched);
    for (int shape = 0; shape < 9; ++shape) {
        assert(For(shape, false, true) == shape && For(shape, true, false) == shape);      // any other body, and switched off: retail
        if (shape != kRemoteCrouched) assert(For(shape, true, true) == shape);             // standing, ducked, in a vent, an NPC's
    }
    std::puts("copy shape: ok"); return 0;
}
