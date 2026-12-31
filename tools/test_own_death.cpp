// A friend killed by its own game's script (game/own_death.h).
#include "game/own_death.h"
#include <cstdio>
using namespace aimp::own_death;
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)
int main() {
    uint8_t b[Bytes]; uint32_t s = 0; CHECK(Encode(7, b, sizeof b) == Bytes && Decode(b, Bytes, s) && s == 7 && !Encode(0, b, sizeof b) && !Encode(7, b, 4) && !Decode(b, 4, s)); b[0] ^= 1; CHECK(!Decode(b, Bytes, s));
    {Watch w; CHECK(!w.Step(true, false, 1000) && !w.Step(true, false, 2400) && w.Step(true, false, 2500) == 1);      // told once it is sure
     CHECK(!w.Step(true, false, 2600) && !w.Step(true, false, 7400) && w.Step(true, false, 7500) == 2);              // and again while nothing has come of it
     CHECK(!w.Step(true, true, 7600) && !w.since && !w.Step(false, false, 7700));                                   // the host's down has come
     CHECK(!w.Step(true, false, 9000) && w.Step(true, false, 10500) == 3); }                                         // the next one is a new one
    {Watch w; CHECK(!w.Step(true, false, 1000) && !w.Step(true, true, 1300) && !w.Step(true, false, 1400) && !w.Step(true, false, 2800)); }      // a blow the host has dealt: its word was on its way
    std::printf(failures ? "%d failures\n" : "own death: ok\n", failures); return failures != 0;
}