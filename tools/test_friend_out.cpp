// The friend quits to the main menu by its own hand (src/net/friend_out.h): the order of the steps, and that saves are only let through at the end of all of them.
#include "net/friend_out.h"
#include <cassert>
#include <cstdio>
int main() {
    using namespace aimp::friend_out;
    {   // The ordinary way.
        Out o; View v; assert(o.Step(v, 1000) == Do::Nothing && !o.Left() && !o.HoldsLoads());
        v.quit = v.held = true; assert(o.Step(v, 1000) == Do::EndCoop && o.phase == Phase::Leaving); v.quit = false;
        for (uint64_t t = 1000; t < 1400; t += 33) assert(o.Step(v, t) == Do::Nothing);          // never with the copy still there
        v.copyGone = true; assert(o.Step(v, 1400) == Do::Go && o.HoldsLoads()); v.held = false;
        assert(o.Step(v, 1500) == Do::Nothing);
        v.inTitle = true; assert(o.Step(v, 5000) == Do::Nothing); v.rests = true;
        assert(o.Step(v, 5100) == Do::Nothing && o.Step(v, 5100 + kRestMs - 1) == Do::Nothing);
        v.rests = false; assert(o.Step(v, 5700) == Do::Nothing); v.rests = true;                 // it began to do something: from the start
        assert(o.Step(v, 5800) == Do::Nothing && o.Step(v, 5800 + kRestMs) == Do::SwitchOff && o.phase == Phase::Profile && o.HoldsLoads());
        assert(o.Step(v, 6400) == Do::Nothing); v.read = true;
        assert(o.Step(v, 6500) == Do::FreeSaves && o.phase == Phase::Out && !o.HoldsLoads() && o.SaysOut(6500) && !o.SaysOut(6500 + kSayMs));
        v.quit = true; assert(o.Step(v, 90000) == Do::Nothing && o.Left());                      // later quits are its own business
    }
    {   // A copy that does not go: the menu is not entered, the player is told and may ask again.
        Out o; View v; v.quit = v.held = true; assert(o.Step(v, 10) == Do::EndCoop); v.quit = false;
        assert(!o.Waits(1000) && o.Waits(2010) && o.Step(v, 10 + kCopyMs - 1) == Do::Nothing && o.Step(v, 10 + kCopyMs) == Do::GiveUp && o.SaysStuck(10 + kCopyMs) && !o.HoldsLoads());
        v.held = false; v.copyGone = true; assert(o.Step(v, 50000) == Do::Nothing);
        v.quit = v.held = true; assert(o.Step(v, 60000) == Do::Nothing && o.phase == Phase::Leaving);
        v.quit = false; assert(o.Step(v, 60010) == Do::Go);
    }
    {   // Without a copy the request has passed already.
        Out o; View v; v.quit = true; assert(o.Step(v, 0) == Do::EndCoop && o.Step(v, 16) == Do::Nothing && o.phase == Phase::Title);
    }
    {   // The profile cannot be read back, or nothing comes of it: blocked for good.
        Out o; o.To(Phase::Profile, 100); View v; v.failed = true; assert(o.Step(v, 200) == Do::KeepBlocked && o.phase == Phase::Unsafe && o.SaysUnsafe(200) && !o.HoldsLoads());
        v = {}; v.read = true; assert(o.Step(v, 300) == Do::Nothing && o.phase == Phase::Unsafe);
        o = {}; o.To(Phase::Profile, 100); v = {}; assert(o.Step(v, 100 + kProfileMs) == Do::KeepBlocked);
        o = {}; o.To(Phase::Title, 100); assert(o.Step(v, 100 + kTitleMs - 1) == Do::Nothing && o.Step(v, 100 + kTitleMs) == Do::KeepBlocked);
    }
    std::puts("friend out: ok");
}
