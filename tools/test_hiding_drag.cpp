#include "game/hiding_drag.h"
#include <cassert>
#include <cstdio>
int main() {
    using aimp::hiding_drag::After;
    After a;
    assert(!a.Passes(false) && !a.Passes(true));             // no drag-out: every state is shown
    a.Ended(false);                                          // "he is out" still waits, behind states from inside
    assert(a.Passes(false) && !a.Passes(true) && a.Waits());
    a.Shown(false); assert(a.Passes(false));                 // however many there are
    a.Shown(true); assert(!a.Passes(false) && !a.Waits());   // out: the next cupboard is shown like any other
    a.Ended(true); assert(!a.Passes(false));                 // it came first, while the drag-out played
    a.Ended(false); a.Ended(false); a.Shown(true); assert(!a.Passes(false));
    a.Ended(false); a.Forget(); assert(!a.Passes(false));    // another partner, another session
    std::puts("hiding_drag ok");
}