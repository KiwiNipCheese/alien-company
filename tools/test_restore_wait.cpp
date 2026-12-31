// A load that waits for zones nobody asks for (src/game/restore_wait.h): cut after 2 s, never one whose zones are on their way.
#include "game/restore_wait.h"
#include <cassert>
#include <cstdio>
using aimp::RestoreWaitPolicy;
int main() {
    {   // Retail alone: the camera's first look asks for the zones within a few steps of the loading screen (15 a second).
        RestoreWaitPolicy p; for (uint64_t t = 1000; t < 1600; t += 66) assert(!p.Answer(false, t)); assert(p.Answer(true, 1666) && !p.cut && p.longestMs < 700); }
    {   // The live save: a zone that was the friend's. 2 s instead of 40.
        RestoreWaitPolicy p; uint64_t t = 5000, end = 0; for (; t < 45000 && !end; t += 66) if (p.Answer(false, t)) end = t; assert(end >= 5000 + p.GraceMs && end < 5000 + p.GraceMs + 100 && p.cut == 1); }
    {   // A step in between that finds a zone still loading does not ask at all (546330 says no first): the time counts from the first question after it.
        RestoreWaitPolicy p; for (uint64_t t = 1000; t < 2500; t += 66) assert(!p.Answer(false, t)); assert(!p.Answer(false, 2500 + p.GapMs + 50) && !p.Answer(false, 2500 + p.GapMs + 1000)); }
    {   // Another load much later begins anew, and the clock's 0 is a time as well.
        RestoreWaitPolicy p; assert(!p.Answer(false, 0) && !p.Answer(false, 1000)); assert(!p.Answer(false, 900000)); assert(!p.Answer(false, 901000) && p.Answer(false, 902000)); }
    std::puts("restore wait: ok"); return 0;
}