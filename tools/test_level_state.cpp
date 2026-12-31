// Offline: the shadow run's packet and comparison (net/level_state.h).
#include "net/level_state.h"
#include <cassert>
#include <cstdio>
using namespace aimp::level_state;

int main() {
    Message m; m.hostNonce = 5; m.clientNonce = 6; m.sequence = 1;
    m.frozen.header.assign(HeaderBytes, 1); m.frozen.stream.assign(1436, 2); m.frozen.rng = 0x1234; m.frozen.counter = 2; m.frozen.digest[4] = 9;
    for (uint32_t i = 0; i < 1041; ++i) m.frozen.table.push_back({i, i * 3, i ^ 7});
    auto bytes = Encode(m); Message d;
    assert(!bytes.empty() && Decode(bytes.data(), unsigned(bytes.size()), d) && d.kind == Kind::Frozen && d.frozen.table == m.frozen.table &&
           d.frozen.stream == m.frozen.stream && d.frozen.rng == 0x1234 && d.frozen.counter == 2 && d.frozen.digest[4] == 9 && d.sequence == 1);
    for (size_t n : {size_t(0), size_t(31), size_t(32), size_t(400), bytes.size() - 1}) assert(!Decode(bytes.data(), unsigned(n), d));
    for (size_t at = 0; at < bytes.size(); at += 97) { auto bad = bytes; bad[at] ^= 0x40; Message x; if (Decode(bad.data(), unsigned(bad.size()), x)) assert(at >= 8 && at < 28); }   // only the nonces are not covered by the sum
    { auto longer = bytes; longer.push_back(0); assert(!Decode(longer.data(), unsigned(longer.size()), d)); }
    // Counts beyond what a game can have are refused although the sum is right.
    { Message x = m; x.frozen.table.resize(RecordMax + 1); auto b = Encode(x); assert(!Decode(b.data(), unsigned(b.size()), d)); }
    { Message x = m; x.frozen.stream.clear(); auto b = Encode(x); assert(!Decode(b.data(), unsigned(b.size()), d)); }
    { Message x = m; x.frozen.header.resize(10); auto b = Encode(x); assert(!Decode(b.data(), unsigned(b.size()), d)); }

    Message r; r.kind = Kind::Raw; r.hostNonce = 5; r.clientNonce = 6; r.sequence = 1;
    Raw& h = r.raw; h.table = {{1, 1, 1}, {2, 1, 5}, {0x0150C701, 9, 0}}; h.campaign[0x0C] = 7; h.bag.assign(16, 3); h.bag[8] = 4; h.items.assign(28, 1); h.items[14] = 2;
    h.collected.assign(8, 6); h.rng = 11; h.roster = {{1, 2}, {3, 4}}; h.generation = 2;
    bytes = Encode(r); assert(Decode(bytes.data(), unsigned(bytes.size()), d) && d.raw.table == h.table && d.raw.bag == h.bag && d.raw.items == h.items && d.raw.roster == h.roster && d.raw.generation == 2);
    { Message x = r; x.raw.roster.resize(RosterMax + 1); auto b = Encode(x); assert(!Decode(b.data(), unsigned(b.size()), d)); }
    { Message x = r; x.raw.items.resize(29); auto b = Encode(x); assert(!Decode(b.data(), unsigned(b.size()), d)); }

    // The same, whatever the order of the rows and whatever the save counter says.
    Raw e = h; std::swap(e.table[0], e.table[1]); std::swap(e.bag[0], e.bag[8]); e.campaign[CampaignSaveCounter] = 9; e.rng = 12;
    // (swapping one byte of two otherwise equal rows is swapping the rows)
    auto same = Compare(h, e); assert(same.Same() && same.rng && !same.counter && same.OneLoad() && Lines(same)[0].find("ALIKE") != std::string::npos);
    { uint32_t a[5], b[5]; Raw f = h; f.campaign[CampaignSaveCounter] = 9; std::swap(f.bag[0], f.bag[8]); Digests(h, a); Digests(f, b); assert(!std::memcmp(a, b, sizeof(a))); f.items[3] ^= 1; Digests(f, b); assert(a[Items] != b[Items] && a[Bag] == b[Bag]); }

    Raw o = h; o.table = {{1, 1, 2}, {0x0150C701, 9, 0}, {7, 7, 7}}; o.campaign[0x0C] = 8; o.items[14] = 3; o.roster = {{3, 4}, {5, 6}};
    auto diff = Compare(h, o); const auto& t = diff.parts[Table];
    assert(!diff.Same() && t.host == 3 && t.here == 3 && t.missing == 1 && t.extra == 1 && t.differ == 1 && diff.table.size() == 3 && diff.campaignWords == 1u << 3);
    assert(diff.parts[Items].missing == 1 && diff.parts[Items].extra == 1 && diff.parts[Bag].Same() && diff.parts[Collected].Same() && diff.roster.missing == 1 && diff.roster.extra == 1);
    const auto lines = Lines(diff); assert(lines.size() == 3 + 1 + 3 + 2 + 2 && !diff.OneLoad() && lines[0].find("DIFFERENT") != std::string::npos);
    Raw v = h; v.table[2].value = 1; bool named = false; for (const auto& l : Lines(Compare(h, v))) named |= l.find("MHQ_Upper/RicardoIsInjured") != std::string::npos; assert(named);
    assert(Lines(diff, 2).size() == 3 + 2 + 1 && !*VariableOf(0) && !*VariableOf(UINT32_MAX) && *VariableOf(kVariableNames[0].entity));
    for (size_t i = 1; i < sizeof(kVariableNames) / sizeof(kVariableNames[0]); ++i) assert(kVariableNames[i - 1].entity < kVariableNames[i].entity);
    // A mission level save is named; whether the switch restores it is decided at the switch (Frozen::missionSave), not here.
    Raw s = h; s.missionSave[1] = 1; assert(Compare(s, h).OneLoad() && Compare(s, h).missionSave);
    // Clocks, a player's own torch and weapon icons (another instance on every machine) and NPCs do not send a friend back for the image; anything else does.
    Raw p = h, q = h; p.table.push_back({0x9F4A5FB2, 0xE5CE2E1D, 0x43958025}); q.table.push_back({0x9F4A5FB2, 0xE5CE2E1D, 0x4395E3A9});
    p.table.push_back({0xD760D500, 1, 1}); q.table.push_back({0xD760D500, 2, 1}); q.roster.push_back({9, 9});
    const auto close = Compare(p, q); assert(!close.Same() && close.OneLoad() && close.clocks == 3);
    assert(ByDoors("Door_Package/IsOpen") && !ByDoors("vent_y075/IsFullyOpen") && NeverTheSame(0xD760D500) && !NeverTheSame(0x0150C701) &&
           ComesLater("npc_random_encounter/activate_encounter") && ComesLater("AMB_01_SCRIPT/current_no_of_encounters") && !ComesLater("Global/NewAmbientLevelID"));
    q.table[1].value = 6; assert(!Compare(p, q).OneLoad());
    // The friend's world a moment behind or ahead of the host's: all right once every value was there; a value it never had is not.
    { Trace t; Raw a = h, b = h; t.Table(h.table); t.Add(Raw(h)); a.table[1].value = 9; a.collected.assign(16, 6); assert(!t.Judge(a).OneLoad());
      b.table[1].value = 9; t.Add(Raw(b)); assert(!t.Judge(a).OneLoad()); b.table[1].value = 10; b.collected.assign(16, 6); t.Add(Raw(b)); const auto r2 = t.Judge(a);
      assert(!r2.Same() && r2.OneLoad() && r2.table.size() == 1 && r2.table[0].passed); assert(!t.Judge(h).parts[Collected].Same() && t.Judge(h).OneLoad());
      a.table.push_back({50, 1, 1}); assert(!t.Judge(a).OneLoad()); b.table.push_back({50, 1, 1}); b.table.push_back({51, 1, 1}); t.Add(Raw(b)); assert(t.Judge(a).OneLoad()); }
    { Message w; w.kind = Kind::Verdict; w.hostNonce = 5; w.clientNonce = 6; w.sequence = 3; auto b = Encode(w); assert(!b.empty() && Decode(b.data(), unsigned(b.size()), d) && d.kind == Kind::Verdict && d.sequence == 3); }
    assert(OneLoadLevel("TECH_HUB") && OneLoadLevel("SOLACE") && !OneLoadLevel("HAB_AIRPORT") && !OneLoadLevel("TECH_RND") && !OneLoadLevel("nowhere") && !OneLoadLevel(nullptr));
    std::puts("level state: ok"); return 0;
}