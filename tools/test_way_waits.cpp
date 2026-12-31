// Ways that shut as soon as one player is through (game/way_waits.h, way_catalog.h).
#include "game/way_waits.h"
#include "game/trigger_policy.h"
#include <cstdio>
#include <cstring>
using namespace aimp::way_waits;
namespace wc = aimp::way_catalog;
static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED %s:%d %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)
static const wc::Table& Of(const char* level) { for (const auto& t : wc::Tables) if (!std::strcmp(t.level, level)) return t; static wc::Table none{}; return none; }
int main() {
    unsigned cars = 0, gates = 0, levels = 0;
    for (const auto& t : wc::Tables) { bool any = false;
        CHECK(t.count <= wc::Capacity);
        for (unsigned i = 0; i < t.count; ++i) { const auto& r = t.rows[i]; (r.car ? cars : gates)++; any |= r.car;
            CHECK(Find(t, r.leaf, r.parent) == &r && std::fabs(r.axis[0] * r.axis[0] + r.axis[1] * r.axis[1] - 1.f) < 1e-2f && r.half[0] > 0 && r.half[1] > 0 && r.half[2] > 0); }
        levels += any; }
    CHECK(cars == 25 && levels == 8 && gates == 3);

    // The ride with the trauma kit. Both places are measured (where they arrived, and where they stood once they were out).
    const auto& shop = Of("HAB_SHOPPINGCENTRE"); const auto* car = Find(shop, 0x552B3CDBu, 0x5999526Fu); CHECK(car && car->car);
    if (!car) return 1;
    const float host[3] = {53.62f, 14.56f, -17.04f}, client[3] = {54.68f, 14.50f, -15.98f}, outHost[3] = {47.29f, 14.48f, -23.43f}, outClient[3] = {48.25f, 14.48f, -22.55f}, nan[3] = {NAN, 14.f, -17.f};
    CHECK(Inside(*car, host) && Inside(*car, client) && !Inside(*car, outHost) && !Inside(*car, outClient) && !Inside(*car, nan));
    unsigned in = 0; for (unsigned i = 0; i < shop.count; ++i) in += Inside(shop.rows[i], host); CHECK(in == 1);                 // of the four cars side by side only this one
    const float below[3] = {53.62f, 9.f, -17.04f}; CHECK(!Inside(*car, below));

    {Way w; CHECK(w.Event(*car, false, true, false, true) == Say::Pass && w.Event(*car, true, true, true, true) == Say::Lend);       // both get in; the copy in the own player's name
     CHECK(w.Event(*car, false, false, true, true) == Say::Hold && w.owed && w.held == 1);                                       // the own player is out, the partner is not
     CHECK(!w.Step(true, true, 1000) && !w.Step(true, true, 900000) && w.owed);                                                  // for as long as it takes
     CHECK(w.Event(*car, true, false, false, true) == Say::Lend && !w.owed);                                                     // the partner is out as well: the car goes
     CHECK(!w.Step(true, false, 901000) && !w.released);}                                                                        // once
    {Way w; CHECK(w.Event(*car, true, false, true, false) == Say::Hold && w.Event(*car, false, false, false, false) == Say::Pass && !w.owed);}      // the other order, on the friend's machine
    {Way w; w.Event(*car, false, false, true, true);                                                                              // the partner's game is gone, or it was set down elsewhere: no word of it
     CHECK(!w.Step(true, false, 5000) && !w.Step(true, true, 5200) && !w.Step(true, false, 5300) && !w.Step(false, false, 5700) && !w.Step(true, false, 6000) && !w.Step(true, false, 6399) && w.Step(true, false, 6400));
     CHECK(w.released == 1 && !w.Step(true, false, 9000));}
    {Way w; w.Event(*car, false, false, true, true); CHECK(!w.Step(true, false, 0xFFFFFF00u) && !w.Step(true, false, 0xFFFFFF80u) && w.Step(true, false, 0x100u));}      // the clock's end
    {Way w; CHECK(w.Event(*car, false, false, false, false) == Say::Pass);}                                                       // alone: retail

    // The reactor of the Solace: the host decides, and only the way out counts.
    const auto* door = Find(Of("SOLACE"), 0xE852B309u, 0xE8FDD2F3u); CHECK(door && !door->car); if (!door) return 1;
    const float junction[3] = {63.8f, -6.3f, -10.4f}, inTheDoor[3] = {46.6f, -4.4f, -10.2f}, through[3] = {44.9f, -4.4f, -10.2f}, above[3] = {53.f, -0.5f, -22.f};
    CHECK(Inside(*door, junction) && Inside(*door, inTheDoor) && !Inside(*door, through) && !Inside(*door, above));
    {Way w; CHECK(w.Event(*door, false, true, true, true) == Say::Hold && w.Event(*door, true, true, true, true) == Say::Hold && w.held == 2);     // the partner behind, then the first one has gone back
     CHECK(!w.Step(true, true, 100) && !w.Step(true, false, 200) && w.Step(true, false, 700));}
    {Way w; CHECK(w.Event(*door, true, true, false, true) == Say::Native && w.Event(*door, false, true, true, false) == Say::Native && w.Event(*door, false, false, true, true) == Say::Native && !w.owed);}
    const auto* lift = Find(Of("HAB_CORPORATEPENT"), 0x0B82A0EFu, 0x50D77144u); const float inCar[3] = {-31.2f, -22.1f, -28.3f}, lobby[3] = {-31.2f, -20.6f, -31.f}, box[3] = {-35.4f, -20.9f, -36.4f}, top[3] = {53.f, 32.3f, 7.f};
    CHECK(lift && Inside(*lift, top) && Inside(*lift, inCar) && !Inside(*lift, lobby) && !Inside(*lift, box));

    // Mission 11's first room: the door out of the airlock shuts behind whoever walks up to the suit lockers.
    const auto* suits = Find(Of("HAB_AIRPORT"), 0xFEAF8C51u, 0xD92B026Du); const float arrival[3] = {-75.43f, 21.64f, -79.f}, inTheRoom[3] = {-69.2f, 21.4f, -78.8f}, locker[3] = {-67.9f, 21.74f, -80.2f};
    CHECK(suits && !suits->car && Inside(*suits, arrival) && !Inside(*suits, inTheRoom) && !Inside(*suits, locker));

    // Each game's own walls are class P in the catalog.
    unsigned own = 0; for (const auto& t : aimp::trigger_catalog::Tables) for (unsigned i = 0; i < t.count; ++i) if (OwnWall(t.rows[i].leaf, t.rows[i].parent)) {
        ++own; CHECK(t.rows[i].cls == aimp::trigger_catalog::Class::P && !std::strcmp(t.level, "SOLACE")); }
    CHECK(own == 2);
    std::printf(failures ? "way_waits: %d failed\n" : "way_waits: ok\n", failures);
    return failures != 0;
}
