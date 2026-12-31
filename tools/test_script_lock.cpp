// What a caught fault leaves locked is given back at the frame boundary, no more and only by the thread that holds it (src/game/script_lock_policy.h).
#include "game/script_lock_policy.h"
#include <cassert>
#include <cstdio>
int main() {
    aimp::script_lock::Guard g;
    for (int i = 0; i < 100; ++i) assert(g.Boundary(7, 0, 0) == 0);
    // Live: three faults in one frame, the lock held three times. All back, once.
    assert(g.Boundary(7, 3, 3) == 3 && g.Boundary(7, 0, 3) == 0 && g.given == 3 && g.times == 1);
    // A fault that left nothing behind.
    assert(g.Boundary(7, 0, 4) == 0);
    // A thread that always stands here with the lock held once keeps that one.
    aimp::script_lock::Guard h; assert(h.Boundary(9, 1, 0) == 0 && h.Boundary(9, 1, 0) == 0 && h.Boundary(9, 3, 1) == 2 && h.Boundary(9, 1, 1) == 0);
    // Held longer without a fault of its own: that is the game's business, and becomes the usual.
    assert(h.Boundary(9, 2, 1) == 0 && h.Boundary(9, 2, 2) == 0);
    // Another thread owns it: this one's own count is 0, nothing is touched. A thread seen for the first time: nobody knows what is usual.
    assert(g.Boundary(8, 0, 1) == 0 && g.Boundary(10, 2, 1) == 0 && g.Boundary(10, 2, 1) == 0);
    // More threads than places: left alone.
    aimp::script_lock::Guard f; for (uint32_t t = 1; t < 20; ++t) f.Boundary(t, 0, 0); assert(f.Boundary(19, 5, 1) == 0 && f.count == 8 && f.Boundary(3, 1, 1) == 1);
    std::puts("script lock: ok");
}
