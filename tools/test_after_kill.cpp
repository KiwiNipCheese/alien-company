// What a kill leaves behind when nobody dies of it, and what a save has kept of one (src/game/after_kill_policy.h).
#include "game/after_kill_policy.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
namespace ak = aimp::after_kill; namespace ac = aimp::after_kill_catalog;
int main() {
    // The table: sorted, complete enough, and the event of the live kill (E11A0230) in it.
    unsigned count = 0, kills = 0; uint32_t before = 0;
    for (const auto& e : ac::kEvents) { assert(e.event > before && (e.mix || e.music)); before = e.event; ++count; kills += ak::KillMix(e.mix) || e.music == ak::kDeathMusic; assert(ak::Find(e.event) == &e); }
    assert(count >= 90 && kills >= 40 && !ak::Find(0) && !ak::Find(0xFFFFFFFFu) && !ak::Find(0x12345678u));
    const auto* live = ak::Find(0xE11A0230u); assert(live && live->mix == ak::kAlienKill && live->music == ak::kDeathMusic);
    const auto* reset = ak::Find(0xEBA4C425u); assert(reset && reset->mix == ak::kDefaultMix && !reset->music);      // LEVEL_RESET

    {   // The partner is killed while this player sits in a cupboard with its muffled mix and tense music: both come back as they were.
        ak::Sounds s; s.Set(ak::kMixGroup, 0x11111111u); s.Set(ak::kMusicGroup, 0x0C772E27u); assert(!s.Dirty());
        assert(s.Event(*live) && s.mixKill && s.musicKill); const auto b = s.Clean(false); assert(b.mix == 0x11111111u && b.music == 0x0C772E27u && !s.Dirty() && !s.Clean(false).mix); }
    {   // This player's own kill out of that cupboard: it stands beside its partner afterwards, in the ordinary mix.
        ak::Sounds s; s.Set(ak::kMixGroup, 0x11111111u); assert(s.Event(*live)); const auto b = s.Clean(true); assert(b.mix == ak::kDefaultMix && b.music == ak::kSilence && s.mix == ak::kDefaultMix); }
    {   // A level reset takes the mix back by itself, not the music.
        ak::Sounds s; s.Event(*live); assert(!s.Event(*reset) && !s.mixKill && s.musicKill); s.NewWorld(); const auto b = s.Clean(false); assert(!b.mix && b.music == ak::kSilence); }
    {   // Other groups, an ordinary mix, a muted music that is no death: nothing to clean.
        ak::Sounds s; s.Set(0x44468E6Au, 5); s.Set(ak::kMixGroup, 0x468283E1u); s.Set(ak::kMusicGroup, ak::kMute); assert(!s.Dirty() && s.mix == 0x468283E1u);
        s.Set(ak::kMusicGroup, ak::kDeathMusic); assert(s.Dirty() && s.music == ak::kMute); }

    // When. Dead: never (retail's load follows). In the kill: not until the view has moved on, or it is over.
    assert(!ak::KillShows({}) && ak::KillShows({true, false, false}) && ak::KillShows({true, true, true}) && ak::KillShows({false, true, false}) && !ak::KillShows({false, true, true}));
    for (const uint32_t t : {1000u, 0xFFFFFF80u}) {
        ak::Quiet q; unsigned cleans = 0; uint32_t at = 0;
        for (uint32_t i = 0; i < 6000; i += 16) { const bool shows = i < 3600, dirty = i >= 800 && !cleans; if (q.Step(shows, dirty, t + i)) { ++cleans; at = i; } }
        assert(cleans == 1 && at >= 3600 + ak::Quiet::Ms && at < 3600 + ak::Quiet::Ms + 48); }
    {   ak::Quiet q; assert(!q.Step(false, false, 5) && !q.Step(false, true, 10) && !q.Step(true, true, 100) && !q.Step(false, true, 300) && q.Step(false, true, 500)); }

    // The blur: every depth is stopped, what follows the Alien is let go before it, each with one pin.
    unsigned stopped = 0; bool detached = false;
    for (const auto& p : ak::kUnblur) { for (const auto d : ak::kDepths) if (p.leaf == d) { assert(p.pin == ak::kPinStop && detached); ++stopped; } detached = detached || p.pin == ak::kPinDetach; }
    assert(stopped == 4 && (0x948445C5u & ak::kRunning) && !(0x948045C1u & ak::kRunning) && !(0x148045C1u & ak::kRunning));      // the words of a running and of a stopped one [emulator]

    // Stations: only one whose pause runs without a use of this player in this world.
    ak::StationUses u; assert(ak::FreeStation(true, u.Has(0xA9198204u)) && !ak::FreeStation(false, u.Has(0xA9198204u)));
    u.Add(0xA9198204u); u.Add(0xA9198204u); u.Add(0); assert(u.count == 1 && !ak::FreeStation(true, u.Has(0xA9198204u)) && ak::FreeStation(true, u.Has(0x1F318D6Cu)));
    for (uint32_t i = 1; i <= 40; ++i) u.Add(i); assert(u.count == u.Most && u.Has(40) && !u.Has(1)); u.Clear(); assert(!u.Has(40));
    // This player's own use: the game's 90 s, or as long as [net] station_pause_s says; a new use counts anew.
    ak::StationPause p; assert(p.Ran(2, false, 1000) == 0 && p.Ran(2, true, 5000) == 0 && p.Ran(2, true, 9999) == 4999);
    assert(!ak::FreeStation(true, true, 4999, 5) && ak::FreeStation(true, true, 5000, 5) && !ak::FreeStation(false, true, 5000, 5));
    assert(!ak::FreeStation(true, true, 89000, 90) && !ak::FreeStation(true, true, 400000, 90) && ak::FreeStation(true, true, 0, 0) && ak::FreeStation(true, false, 0, 90));
    assert(p.Ran(2, false, 10000) == 0 && p.Ran(2, true, 60000) == 0 && p.Ran(2, true, 61000) == 1000 && p.Ran(3, true, 61000) == 0 && p.Ran(16, true, 61000) == 0);
    p.Clear(); assert(p.Ran(2, true, 90000) == 0);
    unsigned levels = 0, stations = 0; for (const auto& s : ac::kStations) { ++levels; stations += s.count; assert(s.count && s.count <= 16 && s.instance[s.count - 1]); }
    assert(levels == 17 && stations >= 65);
    std::puts("after kill: ok"); return 0;
}