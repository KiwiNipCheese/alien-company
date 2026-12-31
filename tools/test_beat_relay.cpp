// Offline: the generated beat catalog (tools/trigger-manifest/beats.py, beat_catalog.h), BTR1 (net/beat_wire.h) and the
// beat relay's decisions (game/beat_policy.h): each beat once per machine, in order, through loss, a busy client, a
// fresh-image join and a repeated request.
#include "game/lift_catalog.h"
#include "game/device_log.h"
#include "game/restored_scripts.h"
#include "game/beat_policy.h"
#include "game/friend_acts.h"
#include "game/together_policy.h"
#include "game/death_clock.h"
#include "game/trigger_catalog.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace bp = aimp::beat_policy;
namespace bc = aimp::beat_catalog;
namespace bw = aimp::beat_wire;
using bp::Side; using bp::Decision;

static const bc::Row* Named(const char* name) {
    for (unsigned i = 0; i < bc::Tables[0].count; ++i) if (std::strstr(bc::Tables[0].rows[i].name, name)) return &bc::Tables[0].rows[i];
    return nullptr;
}

static void Catalog() {
    for (unsigned t = 0; t < bc::TableCount; ++t) {
        const auto& table = bc::Tables[t];
        assert(table.count && table.count <= bc::Capacity && table.probeCount <= bc::ProbeCapacity);
        for (unsigned i = 0; i < table.count; ++i) {
            const auto& r = table.rows[i];
            if (i) {const auto& p = table.rows[i - 1]; assert(p.leaf < r.leaf || (p.leaf == r.leaf && (p.key < r.key || (p.key == r.key && p.parent < r.parent))));}
            assert(r.leaf && r.parent && r.key && r.cutFirst + r.cutCount <= table.cutCount && (!r.close || (r.open && r.once)));
            assert(bp::Find(table, r.leaf, r.key, r.parent) == &r && bp::Candidate(table, r.leaf, r.key));
            assert(!bp::Find(table, r.leaf, r.key, r.parent ^ 1) && !bp::Candidate(table, r.leaf, r.key ^ 1));
            if (r.open) assert(r.once && bp::Candidate(table, r.leaf, r.open) && !bp::Find(table, r.leaf, r.open, r.parent));
            if (r.stepCount) assert(r.cls == bc::Class::Taken || r.cls == bc::Class::Exit || (r.cls == bc::Class::Shared && r.once));
        }
        for (unsigned i = 0; i < table.probeCount; ++i) {const auto* p = bp::FindProbe(table, table.probes[i].leaf, table.probes[i].key); assert(p && p->leaf == table.probes[i].leaf);}
    }
    // M07: the comms keyboard, the Joe's task and the first minigame by the ids the twin scenarios use.
    const auto* keyboard = Named("Use_Keyboard_1.used"); const auto* task = Named("TASK_Use_Console_Standing_High_1.task_finished");
    const auto* game = Named("Mini_games_1.on_success"); const auto* terminal = Named("Reception_Section_1/TerminalContent_1.selected");
    assert(keyboard && keyboard->cls == bc::Class::Shared && keyboard->close && keyboard->leaf == 0x8DB83BE0u && keyboard->parent == 0xD24F940Cu);
    assert(task && task->cls == bc::Class::Host && !task->close && game && game->cls == bc::Class::Shared && game->close);
    assert(terminal && terminal->cutCount == 1 && !terminal->close);
    assert(!Named("Convo_1.started") || std::strstr(Named("Convo_1.started")->name, "M30"));   // the Hughes scene is SCN1's
    const bc::Table none{"", "", nullptr, 0, nullptr, 0, nullptr, 0};
    assert(!bp::Find(none, 1, 2, 3) && !bp::Candidate(none, 1, 2) && !bp::FindProbe(none, 1, 2));
}

static void Wire() {
    bw::Message m; m.kind = bw::Kind::Beat; m.actor = bw::Actor::Client; m.flags = bw::CatchUp | bw::Consume; m.stream = 0x1234567890ABCDEFull;
    m.sequence = 9; m.first = 4; m.leaf = 1; m.parent = 2; m.key = 3; m.subjectLeaf = 5; m.subjectParent = 6; m.generation = 7; m.ms = 8;
    uint8_t b[bw::Bytes]{}; assert(bw::Encode(m, b, sizeof(b)) == bw::Bytes && !bw::Encode(m, b, sizeof(b) - 1));
    bw::Message d; assert(bw::Decode(b, sizeof(b), d) && d.sequence == 9 && d.first == 4 && d.actor == bw::Actor::Client && d.flags == 3 &&
                          d.subjectParent == 6 && d.ms == 8 && d.stream == m.stream);
    assert(!bw::Decode(b, sizeof(b) - 1, d) && !bw::Decode(nullptr, sizeof(b), d));
    for (const unsigned at : {0u, 4u, 5u, 6u, 7u}) {uint8_t bad[bw::Bytes]; std::memcpy(bad, b, sizeof(b)); bad[at] = 0xEE; assert(!bw::Decode(bad, sizeof(bad), d));}
    auto refused = [](bw::Message x) {uint8_t out[bw::Bytes]; return !bw::Encode(x, out, sizeof(out));};
    {auto x = m; x.key = 0; assert(refused(x));} {auto x = m; x.sequence = 3; assert(refused(x));} {auto x = m; x.subjectParent = 0; assert(refused(x));}
    {auto x = m; x.stream = 0; assert(refused(x));}
    bw::Message h; h.kind = bw::Kind::Hello; h.stream = 1; assert(!refused(h)); h.kind = bw::Kind::Ack; assert(!refused(h));
    h.kind = bw::Kind::Request; assert(refused(h)); h.id = 1; h.leaf = h.parent = h.key = 1; assert(!refused(h));
    h.kind = bw::Kind::Verdict; assert(refused(h)); h.verdict = bw::Verdict::Spent; assert(!refused(h));
}

static void Decisions() {
    const auto& keyboard = *Named("Use_Keyboard_1.used"); const auto& task = *Named("task_finished"); const auto& lift = *Named("Lift_logic_Large_1.Going_down");
    const auto& terminal = *Named("TerminalContent_1.selected");
    for (const auto* r : {&keyboard, &task, &lift}) {
        assert(bp::Decide(Side::Off, *r, false, true, false) == Decision::Native);          // no session: retail, even twice
        assert(bp::Decide(Side::Client, *r, false, true, true) == Decision::Replay && bp::Decide(Side::Host, *r, true, true, true) == Decision::Replay);
        assert(bp::Decide(Side::Host, *r, true, false, false) == Decision::Relay);
    }
    assert(bp::Decide(Side::Client, task, false, false, false) == Decision::DropHostDecides);
    assert(bp::Decide(Side::Client, keyboard, false, false, false) == Decision::DropRequest);
    assert(bp::Decide(Side::Client, keyboard, false, true, false) == Decision::DropSpent && bp::Decide(Side::Host, keyboard, false, true, false) == Decision::DropSpent);
    assert(bp::Decide(Side::Client, terminal, false, true, false) == Decision::DropRequest);   // never shuts: never spent
    assert(bp::Decide(Side::Host, task, false, true, false) == Decision::Relay);
    {   // A story pickup: native for whoever takes it, its steps for the other; taken once.
        const bc::Row* tracker = nullptr;for(unsigned i=0;i<bc::Tables[0].count;++i)if(bc::Tables[0].rows[i].cls==bc::Class::Taken&&bc::Tables[0].rows[i].close)tracker=bc::Tables[0].rows+i;
        assert(tracker && tracker->stepCount == 11 && tracker->stepFirst + tracker->stepCount <= bc::Tables[0].stepCount && !tracker->cutCount && tracker->close);
        assert(bp::Decide(Side::Client, *tracker, true, false, false) == Decision::Tell && !bp::Drops(Decision::Tell));
        assert(bp::Decide(Side::Host, *tracker, true, false, false) == Decision::Relay && bp::Decide(Side::Off, *tracker, true, true, false) == Decision::Native);
        assert(bp::Decide(Side::Client, *tracker, true, true, false) == Decision::DropSpent && bp::Decide(Side::Host, *tracker, true, true, false) == Decision::DropSpent);
        for(const auto& t:bc::Tables)for(unsigned i=0;i<t.count;++i){const auto& r=t.rows[i];assert(r.cls!=bc::Class::Taken||r.stepCount);assert(r.stepFirst+r.stepCount<=t.stepCount);
            for(unsigned k=0;k<r.stepCount;++k){const auto& s=t.steps[r.stepFirst+k];assert(s.leaf&&s.parent&&s.method);}}
    }
    // A lift: the host's with lift_relay, either player's own without.
    assert(bp::Decide(Side::Client, lift, true, false, false) == Decision::DropHostDecides && bp::Decide(Side::Client, lift, false, false, false) == Decision::DropRequest);
    assert(!bp::Drops(Decision::Relay) && !bp::Drops(Decision::Replay) && !bp::Drops(Decision::Native) && bp::Drops(Decision::DropRequest));
    // Whose camera: the player who did it; an NPC's beat is the host script's own.
    assert(bp::OwnDoing(Side::Client, bw::Actor::Client) && !bp::OwnDoing(Side::Client, bw::Actor::Host) && !bp::OwnDoing(Side::Client, bw::Actor::None));
    assert(!bp::OwnDoing(Side::Host, bw::Actor::Client) && bp::OwnDoing(Side::Host, bw::Actor::Host) && bp::OwnDoing(Side::Host, bw::Actor::None));
}

static const bc::Table* Level(const char* name) {for (const auto& t : bc::Tables) if (!std::strcmp(t.level, name)) return &t; return nullptr;}
static const bc::Row* In(const char* level, const char* name, unsigned* count = nullptr) {
    const bc::Row* found = nullptr; unsigned n = 0;
    for (const auto& t : bc::Tables) if (!std::strcmp(t.level, level)) for (unsigned i = 0; i < t.count; ++i)
        if (std::strstr(t.rows[i].name, name)) {++n; if (!found) found = &t.rows[i];}
    if (count) *count = n; return found;
}

// Devices whose use point sits deeper than the first rules looked, or that a name hid (beats.py DEVICES), and hands that work
// the world (TAKEN): what was missing.
static void Devices() {
    unsigned n = 0;
    const auto* crank = In("HAB_AIRPORT", "Wall_Generator01.complete", &n); assert(crank && n == 3);
    const auto* ramp = In("HAB_AIRPORT", "Entrance_Area_Section_1/TinyButton_1.Unlocked"); assert(ramp && ramp->leaf == 0xCE60867Bu);
    const auto* brace = In("TECH_COMMS", "Door_Brace_2.unlocked"); assert(brace);
    for (const auto* r : {crank, ramp, brace, In("HAB_SHOPPINGCENTRE", "Wall_Generator01.complete"), In("ENG_ALIEN_NEST", "Wall_Generator_1.complete"),
                          In("SCI_HUB", "Door_Brace_1.unlocked")}) {
        assert(r && r->cls == bc::Class::Shared && r->once && !r->close && r->stepCount && !r->cutCount);
        // Whoever does it first, once: the other's own use and a control giving its output again are dropped.
        assert(bp::Decide(Side::Host, *r, true, false, false) == Decision::Relay && bp::Decide(Side::Client, *r, true, false, false) == Decision::DropRequest);
        assert(bp::Decide(Side::Host, *r, true, true, false) == Decision::DropSpent && bp::Decide(Side::Client, *r, true, true, false) == Decision::DropSpent);
        assert(bp::Decide(Side::Client, *r, true, true, true) == Decision::Replay && !bp::AlreadyHere(*r, false, true));
    }
    assert(crank->open && ramp->open && !brace->open && brace->stepCount == 12);      // a brace never comes back
    In("TECH_HUB", "Door_Brace_", &n); assert(n == 5); In("TECH_RND", "Door_Brace_", &n); assert(n == 2);
    const auto* sweeper = In("HAB_AIRPORT", "Terminal_Section_1/Use_1.used"); assert(sweeper && sweeper->cls == bc::Class::Shared && sweeper->close && !sweeper->stepCount);
    const auto* cart = In("SCI_ANDROIDLAB", "Use_go_cart_go.used"); assert(cart && cart->cls == bc::Class::Shared && !cart->once);
    // The med bed: used natively by whoever lies on it, again and again; the other machine's bed moves with it.
    const auto* bed = In("BSP_TORRENS", "Torrens_1/Use_2.used"); assert(bed && bed->cls == bc::Class::Taken && !bed->once && bed->stepCount >= 4);
    assert(bp::Decide(Side::Client, *bed, true, true, false) == Decision::Tell && bp::Decide(Side::Host, *bed, true, true, false) == Decision::Relay);
    // Both took the same thing at the same moment: the other's steps do not run on top of one's own.
    const auto* tracker = In("TECH_COMMS", "M07_Pt1/Use_2.used"); assert(tracker && tracker->once);
    assert(bp::AlreadyHere(*tracker, false, true) && !bp::AlreadyHere(*tracker, false, false) && !bp::AlreadyHere(*tracker, true, true) && !bp::AlreadyHere(*bed, false, true));
}

// Devices that do their own work from a part inside them (Table::opens), and those with more than one outcome.
static void Parts() {
    unsigned n = 0, opens = 0;
    for (const auto& t : bc::Tables) for (unsigned i = 0; i < t.openCount; ++i) {
        const auto& o = t.opens[i]; ++opens; assert(o.row < t.count);
        const auto& r = t.rows[o.row]; assert(r.once && !r.open && !r.close && r.leaf != o.leaf);
        assert(bp::Opened(t, o.leaf, o.key, o.parent) == &r && bp::Candidate(t, o.leaf, o.key) && !bp::Opened(t, o.leaf, o.key, o.parent ^ 1) && !bp::Find(t, o.leaf, o.key, o.parent)); }
    In("ENG_REACTORCORE", "Grab_and_pull_1.level_is_pulled", &n); assert(n == 4); In("SCI_ANDROIDLAB", "Grab_and_pull_1.level_is_pulled", &n); assert(n == 10);
    const auto* fuse = In("TECH_HUB", "AccessCorridor/Grab_and_pull_1.level_is_pulled", &n); assert(fuse && n == 1 && fuse->once && fuse->stepCount == 1);
    assert(opens == 45);
    // Heard by the level inside the device, past its own outputs: the two levers of the conduit, both live again with the same Lock as their
    // control; APOLLO's memory units, shut for the other player; the look at the ion torch's vent, once (it says so every frame).
    const auto* lever = In("TECH_RND", "Door_Mechanism_Front/PullLever.level_is_pulled", &n); assert(lever && n == 2 && lever->cls == bc::Class::Shared && lever->once && !lever->stepCount);
    const auto& rnd = *Level("TECH_RND"); unsigned locks = 0;
    for (unsigned i = 0; i < rnd.openCount; ++i) if (rnd.rows[rnd.opens[i].row].leaf == lever->leaf) {++locks; bool own = false;
        for (unsigned k = 0; k < rnd.count; ++k) own |= rnd.rows[k].leaf == rnd.opens[i].leaf && rnd.rows[k].parent == rnd.opens[i].parent && rnd.rows[k].open == rnd.opens[i].key; assert(own);}
    assert(locks == 2);
    In("TECH_RND", "TASK_Use_Console_Standing_Standard_1.task_started", &n); assert(n == 1);
    for (const char* unit : {"Mini_games_1.on_exit_success", "Mini_games_2.on_exit_success"}) {const auto* u = In("TECH_MUTHRCORE", unit, &n); assert(u && n == 2 && u->once && u->close && u->open);}
    // [net] friend_acts: every row that came with a group is found by it, and no other row is.
    namespace fa = aimp::friend_acts; unsigned of[10]{};
    for (const auto& t : bc::Tables) for (unsigned i = 0; i < t.count; ++i) for (unsigned g = 0; g < 10; ++g) of[g] += fa::OfBeat(t.rows[i].leaf, t.rows[i].key) == 1u << g;
    const auto* dead = In("SCI_ANDROIDLAB", "M21_Pt01/Android_NPC_showroom_keycard.killed"); assert(dead && !fa::OfBeat(dead->leaf, dead->key));   // an older beat of the same entity stays
    assert(of[0] == 7 && of[1] == 3 && of[2] == 0 && of[3] == 0 && of[4] == 4 && of[5] == 1 && of[6] == 1 && of[7] == 6);
    assert(fa::Parse("levers") == 1 && fa::Parse(" Levers, explosion;torch ") == 35 && of[9] == 1 && fa::Parse("shuttle") == (fa::Shuttle | fa::Solace) && fa::Parse("all") == 1023 && fa::Parse("moments") == 256 && fa::Parse("") == 0 && fa::Parse("lever none 1") == 0 && !fa::Parse(nullptr));
    assert(fa::Counts(3, false, 0) == 3 && fa::Counts(3, true, 0) == 0 && fa::Counts(3, true, fa::kTold | 33) == 33 && fa::Counts(255, true, fa::kTold) == 0);   // the host's list counts for both
    assert(fa::On(0, fa::None) && !fa::On(1, fa::Torch) && fa::On(fa::All, fa::Shuttle) && fa::OfVolume(0xA7745007u, 0x84D870A9u) == fa::Comms30 && !fa::OfVolume(0x5E3712E9u, 0xEFD4F4D9u));
    const auto* look = In("ENG_REACTORCORE", "Cutting_VentDoor_1/UI_Icon_1.highlight", &n); assert(look && n == 1 && look->cls == bc::Class::Shared && look->once);
    // A hack box says it is done, and says so again when the player lets go of it: the first must not swallow the second.
    const auto* done = In("TECH_MUTHRCORE", "Hacking_Standalone_3.HackSucceeded"); const auto* let = In("TECH_MUTHRCORE", "Hacking_Standalone_3.HackSucceededExited");
    if (done == let) for (const auto& t : bc::Tables) for (unsigned i = 0; i < t.count; ++i) if (std::strstr(t.rows[i].name, "Hacking_Standalone_3.HackSucceeded") && &t.rows[i] != let && t.rows[i].leaf == let->leaf && t.rows[i].parent == let->parent) done = &t.rows[i];
    assert(done && let && done != let && done->leaf == let->leaf && done->once && let->once && done->open && done->open == let->open);
    const bc::Row copy = *done;                                      // as the relay holds it (device_ventcover_client: counted twice)
    assert(bp::SpendsWith(copy, *done) && !bp::SpendsWith(copy, *let));
    assert(bp::SpendsWith(*done, *done) && !bp::SpendsWith(*done, *let) && !bp::SpendsWith(*let, *done));
    // A minigame that shuts itself is shut for its other outcome too.
    const auto* game = In("TECH_COMMS", "InternalComms_Section_1/Mini_games_1.on_success"); assert(game && game->close);
    bc::Row other = *game; other.key ^= 1; assert(bp::SpendsWith(*game, other)); other.parent ^= 1; assert(!bp::SpendsWith(*game, other));
    In("TECH_COMMS", "Cutting_1.finish_cut", &n); assert(n == 4); In("TECH_COMMS", "open_vent_from_inside", &n); assert(n == 4);
    const auto* platform = In("TECH_COMMS", "Small_Engineering_Lift_1/TinyButton_2.button_is_pushed"); assert(platform && !platform->once);   // up and down, again and again
}

// A lift inside a level: the client gets the car's arrival at each floor, which sets the call buttons (lift_androidlab_call).
static void LiftArrivals() {
    namespace lc = aimp::lift_catalog;
    unsigned lifts = 0;
    for (unsigned t = 0; t < lc::TableCount; ++t) for (unsigned l = 0; l < lc::Tables[t].count; ++l) {
        const auto& lift = lc::Tables[t].lifts[l]; const bc::Table* beats = nullptr; unsigned rows = 0;
        for (const auto& b : bc::Tables) if (!std::strcmp(b.level, lc::Tables[t].level)) beats = &b;
        for (unsigned r = 0; beats && r < beats->count; ++r) if (beats->rows[r].parent == lift.parent && std::strstr(beats->rows[r].name, " Powered at the top")) ++rows;
        for (unsigned r = 0; beats && r < beats->count; ++r) if (beats->rows[r].parent == lift.parent && std::strstr(beats->rows[r].name, "1 Powered At the bottom")) {
            ++rows; assert(beats->rows[r].cls == bc::Class::Lift && bp::Effective(beats->rows[r].cls, true) == bc::Class::Host); }
        assert(rows == (lift.levelLoad ? 0u : 3u)); lifts += !lift.levelLoad;
    }
    assert(lifts == 7);
}
// The log says when a player uses something nothing carries (device_log.h).
static void DeviceLog() {
    namespace dl = aimp::device_log; namespace dc = aimp::device_catalog;
    unsigned shared = 0, kept = 0;
    for (const auto& t : dc::Tables) {
        assert(dl::Select(t.level) == &t);
        for (unsigned i = 0; i < t.count; ++i) {
            const auto& p = t.points[i]; assert(p.how < dc::HowCount && dl::Find(t, p.leaf, p.parent) == &p);
            assert(!i || t.points[i - 1].leaf < p.leaf || (t.points[i - 1].leaf == p.leaf && t.points[i - 1].parent < p.parent));
            dl::Reason(t, p.leaf, p.parent) ? ++kept : ++shared;
        }
    }
    assert(shared > 2000 && kept > 100 && !dl::Select("no level") && !dl::Select(nullptr));
    assert(!std::strcmp(dl::Reason(dc::Tables[0], 1, 1), "in no table"));
    dl::Gate g; assert(g.Pass(1, 1, 0) && !g.Pass(1, 1, 500) && !g.Pass(2, 1, 900) && g.Pass(2, 1, 1000) && !g.Pass(1, 1, 9999) && g.Pass(1, 1, 10000));
    dl::Gate wrap; assert(wrap.Pass(1, 1, 0xFFFFFF00u) && !wrap.Pass(1, 1, 0x100) && wrap.Pass(1, 1, 10000));
}

// M04's Axel, 748 times in 3 minutes: the journal keeps the real beats for a friend who joins again.
static void Storm() {
    bp::Repeats r; unsigned news = 0; for (uint32_t i = 0; i < 748; ++i) news += r.News(5000 + i * 133); assert(news == bp::kRepeatBurst);
    uint32_t now = 5000 + 748 * 133; assert(!r.News(now)); assert(r.News(now + bp::kRepeatGapMs) && r.News(now + bp::kRepeatGapMs + 10));   // quiet, then news again
    bp::Repeats slow; for (uint32_t i = 0; i < 100; ++i) assert(slow.News(i * bp::kRepeatGapMs));                              // a slow retry is not a storm
    bp::Repeats wrap; assert(wrap.News(0xFFFFFFF0u) && wrap.News(5) && wrap.run == 2);
    bp::Journal<256> j; bp::Entry e; e.leaf = 1; e.parent = e.key = 1; for (int i = 0; i < 40; ++i) {e.leaf = 100 + i; j.Add(e);}
    bp::Repeats storm; e.leaf = 1; for (uint32_t i = 0; i < 748; ++i) if (storm.News(i * 133)) j.Add(e);
    assert(j.kept == 40 + bp::kRepeatBurst && j.At(1) && j.At(1)->leaf == 100);
}

using J = bp::Journal<8>;
static bp::Entry E(uint32_t leaf) {bp::Entry e; e.leaf = leaf; e.parent = e.key = 1; return e;}

// Host -> client over a link that loses what `lose` names; returns what the client applied.
struct Link {
    J journal; bp::Cursor cursor; bp::Receiver rx; std::vector<uint32_t> applied; uint32_t now = 1000; uint64_t stream = 77; unsigned sends = 0;
    template<class Lose> void Pump(Lose lose, bool ack = true, bool room = true) {
        now += 100;
        cursor.Resend(now, 2000);
        while (int32_t(journal.last - cursor.next) >= 0) {
            const auto* e = journal.At(cursor.next);
            if (!e) {cursor.first = cursor.next = journal.First(); cursor.acked = cursor.next - 1; continue;}
            const auto sequence = cursor.next++; cursor.sentAt = now; ++sends;
            if (lose(sequence)) continue;
            if (rx.Admit(stream, sequence, cursor.first, room) == bp::Receiver::Result::Accept) applied.push_back(e->leaf);
        }
        if (ack && rx.started) cursor.Ack(rx.high);
    }
};

static void Once() {
    const auto never = [](uint32_t) {return false;};
    // Both players looked up at the same moment: the friend asks knowing only what came before the host's own firing.
    {J j; auto e = E(1); e.leaf = 1; e.parent = 2; e.key = 3; bc::Row row{}; row.leaf = 1; row.parent = 2; row.key = 3;
     j.Add(E(7)); assert(!j.FiredSince(0, row)); j.Add(e); j.Add(E(8));
     assert(j.FiredSince(1, row) && !j.FiredSince(2, row) && !j.FiredSince(3, row)); row.key = 4; assert(!j.FiredSince(0, row));
     for (int i = 0; i < 8; ++i) j.Add(E(9)); row.key = 3; assert(!j.FiredSince(1, row));}
    {Link l; l.cursor.Admit(1, l.journal.First(), l.journal.last, true);          // admitted before any beat
        for (uint32_t i = 1; i <= 3; ++i) l.journal.Add(E(i));
        l.Pump(never); l.Pump(never); assert((l.applied == std::vector<uint32_t>{1, 2, 3}) && l.sends == 3 && l.cursor.acked == 3);
        l.now += 10000; l.Pump(never); assert(l.sends == 3);}                         // all acknowledged: silence
    {Link l; l.cursor.Admit(1, 1, 0, true); for (uint32_t i = 1; i <= 4; ++i) l.journal.Add(E(i));
        l.Pump([](uint32_t s) {return s == 2;}); assert((l.applied == std::vector<uint32_t>{1}));   // 3 and 4 wait for 2
        l.Pump(never); assert(l.applied.size() == 1);                              // not before the resend is due
        l.now += 2000; l.Pump(never); assert((l.applied == std::vector<uint32_t>{1, 2, 3, 4}));}
    {Link l; l.cursor.Admit(1, 1, 0, true); l.journal.Add(E(1)); l.Pump(never, false);   // the acknowledgement was lost
        l.now += 2000; l.Pump(never); assert((l.applied == std::vector<uint32_t>{1}) && l.sends == 2 && l.cursor.acked == 1);}
    {Link l; l.cursor.Admit(1, 1, 0, true); l.journal.Add(E(1)); l.Pump(never, true, false); assert(l.applied.empty());   // no room
        l.now += 2000; l.Pump(never); assert((l.applied == std::vector<uint32_t>{1}));}
}

static void Joins() {
    const auto never = [](uint32_t) {return false;};
    // First admission: both loaded together, the host's script ran two beats before the friend was admitted.
    {Link l; l.journal.Add(E(1)); l.journal.Add(E(2)); l.cursor.Admit(1, l.journal.First(), l.journal.last, true); l.journal.Add(E(3));
        assert(l.cursor.Flags(2) == (bw::CatchUp | bw::Consume) && l.cursor.Flags(3) == 0);
        l.Pump(never); assert((l.applied == std::vector<uint32_t>{1, 2, 3}));}
    // Its place is made while it still loads: 3 and 4 happen before its first answer. They are from before it came (CatchUp), but its own script did not
    // fire them (never Consume). 5 comes after it. All five arrive.
    {Link l; l.journal.Add(E(1)); l.journal.Add(E(2)); l.cursor.Admit(1, l.journal.First(), l.journal.last, true); l.journal.Add(E(3)); l.journal.Add(E(4));
        l.cursor.Hear(l.journal.last); l.journal.Add(E(5));
        assert(l.cursor.Flags(1) == (bw::CatchUp | bw::Consume) && l.cursor.Flags(2) == (bw::CatchUp | bw::Consume));
        assert(l.cursor.Flags(3) == bw::CatchUp && l.cursor.Flags(4) == bw::CatchUp && l.cursor.Flags(5) == 0);
        l.cursor.Hear(l.journal.last); assert(l.cursor.Flags(5) == 0 && l.cursor.admitted == 2);          // only the first answer counts
        l.Pump(never); assert((l.applied == std::vector<uint32_t>{1, 2, 3, 4, 5}));}
    // A friend who joins from an image taken after beat 2 holds 1 and 2: it gets 3 (fired while it loaded) and 4.
    {Link l; for (uint32_t i = 1; i <= 2; ++i) l.journal.Add(E(i)); const auto mark = l.journal.last; l.journal.Add(E(3));
        l.cursor.Admit(1, mark + 1, l.journal.last, false); l.journal.Add(E(4));
        assert(l.cursor.Flags(3) == bw::CatchUp && l.cursor.Flags(4) == 0);
        l.Pump(never); assert((l.applied == std::vector<uint32_t>{3, 4}));
        // Admitted again without a load between (the same process and receiver): nothing a second time.
        l.cursor.Admit(1, mark + 1, l.journal.last, false); l.journal.Add(E(5)); l.Pump(never); assert((l.applied == std::vector<uint32_t>{3, 4, 5}));}
    // A new load on the host: the sequence goes on, the friend's new receiver starts with it.
    {Link l; l.journal.Add(E(1)); l.journal.Forget(); assert(l.journal.First() == 2 && !l.journal.At(1));
        l.cursor.Admit(1, l.journal.First(), l.journal.last, true); l.journal.Add(E(9)); l.Pump(never); assert((l.applied == std::vector<uint32_t>{9}));}
    // More than the journal keeps while a friend lags: it goes on with the oldest kept, and the loss is counted.
    {Link l; l.cursor.Admit(1, 1, 0, true); l.journal.Add(E(1)); l.Pump(never); for (uint32_t i = 2; i <= 12; ++i) l.journal.Add(E(i));
        l.Pump(never); assert(l.applied.size() == 9 && l.applied[1] == 5 && l.applied.back() == 12 && l.rx.lost == 3);}
    {J j; assert(j.First() == 1 && !j.At(0) && !j.At(1)); for (uint32_t i = 1; i <= 20; ++i) assert(j.Add(E(i)) == i);
        assert(j.First() == 13 && j.At(13)->leaf == 13 && j.At(20)->leaf == 20 && !j.At(12) && !j.At(21));}
}

// A friend who comes back: the devices used up before it came (its own pickup among them) are told once, each device's outputs
// in rows of their own, a few per tick, and a device that opened again is not among them.
static void SpentBefore() {
    bw::Message m; m.kind = bw::Kind::Spent; m.stream = 1; m.leaf = m.parent = m.key = 3; uint8_t b[bw::Bytes]; bw::Message d;
    assert(bw::Encode(m, b, sizeof(b)) == bw::Bytes && bw::Decode(b, sizeof(b), d) && d.kind == bw::Kind::Spent && d.key == 3);
    m.key = 0; assert(!bw::Encode(m, b, sizeof(b)));
    bool once = false, taken = false;
    for (unsigned t = 0; t < bc::TableCount; ++t) {
        const auto& table = bc::Tables[t]; bp::Cursor c; c.Admit(1, 1, 0, true); unsigned told = 0, want = 0;
        for (unsigned i = 0; i < table.count; ++i) want += table.rows[i].once && i % 3 == 0;
        for (uint32_t i; (i = bp::NextSpent(c, table, [](uint32_t r) {return r % 3 == 0;})) < table.count; ++told) {
            const auto& r = table.rows[i]; assert(r.once && i % 3 == 0); once = true; taken |= r.cls == bc::Class::Taken;
            // What the friend's own second use then is: nothing for the story, whoever took it first.
            assert(bp::Decide(Side::Client, r, true, true, false) == Decision::DropSpent || r.cls == bc::Class::Lift || r.cls == bc::Class::Host);
        }
        assert(told == want && bp::NextSpent(c, table, [](uint32_t) {return true;}) == table.count);   // once per admission
        c.Admit(1, 1, 0, true); assert(!c.told);
        assert(bp::NextSpent(c, table, [](uint32_t) {return false;}) == table.count);
    }
    assert(once && taken);
    assert(bp::FlagDigit(0x948047D1u) == '7' && bp::FlagDigit(0x94804151u) == '0' && bp::FlagDigit(0x948041D1u) == '1' && bp::FlagDigit(0x14804751u) == '6');
}

// "A save was restored" (CheckpointRestoredNotify) is not for a friend who joins a running world: the self-destruct console's lid and
// rods were rewound for it alone. The cut panels' own pose is put back for everybody.
static void Restored() {
    namespace rs = aimp::restored_scripts; unsigned all = 0; bool console = false, hospital = false;
    assert(!rs::joining);
    for (unsigned t = 0; t < bc::TableCount; ++t) {
        const auto& table = bc::Tables[t]; all += table.restoredCount;
        for (unsigned i = 0; i < table.restoredCount; ++i) {
            const auto& r = table.restored[i]; assert(r.leaf && r.parent && r.key);
            assert(rs::Drops(table.restored, table.restoredCount, true, r.leaf, r.parent, r.key));
            assert(!rs::Drops(table.restored, table.restoredCount, false, r.leaf, r.parent, r.key));      // its own save
            assert(!rs::Drops(table.restored, table.restoredCount, true, r.leaf, r.parent, r.key ^ 1) && !rs::Drops(table.restored, table.restoredCount, true, r.leaf, r.parent ^ 1, r.key));
            console |= !std::strcmp(table.level, "ENG_TOWPLATFORM") && r.leaf == 0x65A5C90Eu;
            hospital |= !std::strcmp(table.level, "SCI_HOSPITALUPPER") && r.leaf == 0xC7BBD83Du;
            assert(r.leaf != 0x8AC954EEu);                                                                // mission 22 raises its core with it
        }
    }
    assert(console && hospital && all < 40);                                                              // 1322 cut panels are not among them
}

static void Requests() {
    bp::Answers a; bool known = false;
    assert(a.Find(5, 1, known) == bw::Verdict::None && !known); a.Queue(1);
    assert(a.Find(5, 1, known) == bw::Verdict::None && known);                   // asked again while it waits: not queued twice
    a.Set(1, bw::Verdict::Applied); assert(a.Find(5, 1, known) == bw::Verdict::Applied && known);
    a.Queue(2); a.Set(2, bw::Verdict::Spent); assert(a.Find(5, 2, known) == bw::Verdict::Spent && a.Find(5, 1, known) == bw::Verdict::Applied);
    assert(a.Find(6, 1, known) == bw::Verdict::None && !known);                  // another client process
}

// A walk that only fails counts as arrived once, after both the tries and the time; one that pauses or arrives starts over.
static void Walks() {
    {bp::Stuck w; unsigned ended = 0; uint32_t at = 0; for (uint32_t t = 0; t < 60000; t += 240) if (w.Failed(1000 + t)) {++ended; at = t;}
        assert(ended == 1 && at >= bp::kWalkMs && at < bp::kWalkMs + 240 && w.arrived);}
    {bp::Stuck w; for (uint32_t t = 0; t < 60000; t += 10000) assert(w.Failed(t) == (t >= 70000));}      // too few tries
    {bp::Stuck w; for (uint32_t t = 0; t < 19000; t += 500) assert(!w.Failed(t)); w.Succeeded(); for (uint32_t t = 19000; t < 38000; t += 500) assert(!w.Failed(t));}
    unsigned axel = 0;
    for (const auto& t : bc::Tables) for (unsigned i = 0; i < t.walkCount; ++i) {const auto& w = t.walks[i];
        assert(w.leaf && w.parent && w.failed && w.succeeded && t.walkCount <= bc::WalkCapacity);
        axel += std::strstr(w.name, "CMD_GoTo_65") != nullptr || std::strstr(w.name, "CMD_GoTo_75") != nullptr;}
    assert(axel == 2);
}

// A button or a device only ever moves the player who uses it (tools/trigger-manifest/holds.py, beat_policy.h Holds).
static bool Has(const bc::Table& t, const bc::Row& r, uint32_t leaf, uint32_t step = 0) {
    for (unsigned i = 0; i < r.holdCount; ++i) {const auto& h = t.holds[r.holdFirst + i]; if (h.leaf != leaf) continue;
        if (!step) return true; for (unsigned k = 0; k < h.stepCount; ++k) if (t.steps[h.stepFirst + k].leaf == step) return true;}
    return false;}
static void OwnPlayer() {
    using H = bp::Holds<4>; using bp::Doer;
    for (const auto& t : bc::Tables) {
        for (unsigned i = 0; i < t.holdCount; ++i) {const auto& h = t.holds[i]; assert(h.leaf && h.parent && h.stepFirst + h.stepCount <= t.stepCount && (h.key > bp::kPropKey || !h.stepCount));}
        for (unsigned i = 0; i < t.count; ++i) {const auto& r = t.rows[i]; assert(r.holdFirst + r.holdCount <= t.holdCount && r.holdCount <= bc::HoldCapacity);
            assert(!r.holdCount || r.cls != bc::Class::Host);}                                      // an NPC's answer is nobody's button
    }
    // The record units of the flight recorder room: no hand on the button for the other one, but the unit turns
    // (its GlobalEvent "UseRecordUnit" with value 2 hangs behind the end of that animation).
    const auto& hub = *Level("TECH_HUB"); unsigned n = 0;
    const auto* unit = In("TECH_HUB", "USE_RecordUnit.used", &n); assert(unit && n == 4 && unit->holdCount == 1 && Has(hub, *unit, 0x8F97B6CFu, 0xBA13EA3Bu));
    // Mission 2: the wrench blow, the crowbar, the torch, the two-man switch; the blow's own story (Axel runs on) still comes.
    const auto& air = *Level("HAB_AIRPORT");
    const auto* blow = In("HAB_AIRPORT", "M04_Pt01/test_melee_attack.on_pressed_shoot"); assert(blow && Has(air, *blow, 0x29CD8644u));
    for (const char* name : {"M04_Pt01/Use_6.used", "M04_Pt01/Use_take_troch_from_axel.used", "M04_Pt01/Use_two_man_switch.used"}) assert(In("HAB_AIRPORT", name)->holdCount);
    uint32_t props[8][2]; assert(bp::PropsOf(air, blow->leaf, blow->parent, props, 8) == 0);
    unsigned scenes = 0, held = 0; for (unsigned i = 0; i < blow->holdCount; ++i) {const auto& h = air.holds[blow->holdFirst + i]; scenes += h.key == bp::kSceneKey;
        if (h.key == bp::kSceneKey) held = bp::PropsOf(air, h.leaf, h.parent, props, 8);} assert(scenes == 1 && held >= 1);
    // The tool that breaks: a box, for the one who picks it up. What takes both stays without holds, each with its reason in holds.py.
    assert(hub.aloneCount == 1); bool tool = false;
    for (unsigned i = 0; i < hub.aloneCount; ++i) {const auto& a = hub.alones[i]; assert(a.holdCount >= 3);
        tool |= std::strstr(a.name, "pt_StartHackToolPickup.on_entered") != nullptr;}
    // What comes later in that scene comes with the walker's own beats: the android when he lies there, its attack when he is up again.
    for (const char* name : {"M14_Pt02/CMD_PlayAnimation_3.start_applied", "M14_Pt02/CMD_PlayAnimation_1.finished"}) {
        const auto* r = In("TECH_HUB", name); assert(r && r->cls == bc::Class::Taken && r->once && r->stepCount);
        for (unsigned h = 0; h < r->holdCount; ++h) assert(hub.holds[r->holdFirst + h].always);}
    assert(tool);
    for (const char* name : {"M21_Pt01/Use_9.used", "M21_Pt01/Use_12.used"}) assert(!In("SCI_ANDROIDLAB", name)->holdCount);
    assert(!In("SOLACE", "ENVIRONMENT_Solace_1/Use_1.used")->holdCount && !In("HAB_AIRPORT", "SuitCupboard_3/UI_Icon_1.start")->holdCount);

    const bc::Hold list[] = {{1, 10, 100, 0, 0, true}, {2, 10, 200, 0, 0, false}, {3, 10, bp::kSceneKey, 0, 0, true}, {4, 10, bp::kPropKey, 0, 0, true}};
    const uint32_t now = 0xFFFFFF00u;                                                               // across the tick wrap
    {H h; assert(!h.Candidate(1, 100) && !h.Take(1, 10, 100, false, now)); h.Set(list, 0, 4, Doer::Partner, now);
        assert(h.live == 3 && h.Candidate(1, 100) && !h.Candidate(1, 101) && !h.Candidate(3, bp::kSceneKey) && !h.Take(1, 11, 100, false, now));
        assert(h.Take(1, 10, 100, true, now + 9000) == &list[0] && !h.Take(1, 10, 100, true, now + 9000));   // begins something: whatever this player does, once
        assert(!h.Take(2, 10, 200, true, now + 10) && h.Take(2, 10, 200, false, now + 20) == &list[1]);      // ends something: its own while it is in one
        assert(h.SceneOf(3, 10, now) == Doer::Partner && h.SceneOf(3, 10, now + bp::kHoldMs) == Doer::Unknown);}
    {H h; h.Set(list, 0, 4, Doer::Partner, now); assert(!h.Take(2, 10, 200, false, now + bp::kHoldEndMs) && h.Take(1, 10, 100, false, now + bp::kHoldMs - 1) == &list[0]);}
    {H h; h.Set(list, 0, 4, Doer::Partner, now); h.Set(list, 0, 4, Doer::Own, now + 5);              // the own player does it itself: nothing is held from it
        assert(!h.Take(1, 10, 100, false, now + 6) && !h.Take(2, 10, 200, false, now + 6) && h.SceneOf(3, 10, now + 6) == Doer::Own);}
    // Mission 10's end scene: it is left out with everything behind it, or, without a body of the partner to play it, nothing is. It brings the other
    // player whatever the option says.
    {const auto& t = *Level("SCI_HOSPITALLOWER"); const auto* r = In("SCI_HOSPITALLOWER", "M10_E3/[M10]_EscapeSequence_3.on_entered"); assert(r && r->holdCount >= 7);
     const auto* g = bp::TogetherOf(t, unsigned(r - t.rows)); assert(g && g->body && bp::BringsAlong(*g, false) && bp::BringsAlong(*g, true) && !bp::BringsAlong(*g, false, false));
     bp::Holds<32> all; const uint32_t now = 5000; all.Set(t.holds, r->holdFirst, r->holdCount, Doer::Partner, now); assert(all.live && all.SceneOf(0xB1AAD2B3u, 0x6D42B763u, now) == Doer::Partner);
     assert(!all.TakesAll(t, 0xB1AAD2B3u, 1, now) && all.live && all.TakesAll(t, 0xB1AAD2B3u, 0x6D42B763u, now) && !all.live && !all.TakesAll(t, 0xB1AAD2B3u, 0x6D42B763u, now));
     unsigned bodies = 0; for (const auto& x : bc::Tables) for (unsigned i = 0; i < x.togetherCount; ++i) bodies += x.togethers[i].body; assert(bodies == 1);}
    // The last mission: every way of it that goes one way only, in the order of the story; the trolley's press stops the clock, which its lever's end does not.
    {const auto& t = *Level("ENG_TOWPLATFORM"); const char* names[] = {"M33_Pt01/TUNNEL_ALIEN_SCENE.on_entered", "Tunnels_Section_1/TRIGGER_ROOM_SHIFT.on_entered", "Platform_Section_1/LandOnElevator.on_entered",
        "Platform_Section_1/FallOffLadder.on_entered", "Platform_Section_1/Use_2.used", "M33_Pt01/InAirlock.on_entered", "Small_Engineering_Lift_1/TinyButton_2.button_is_pushed", "Trolley/Wall_Control_Package_1.Interacted"};
     assert(t.togetherCount == std::size(names));
     for (unsigned i = 0; i < t.togetherCount; ++i) {const auto& s = t.togethers[i]; const auto& r = t.rows[s.row];
        assert(!std::strcmp(r.name, names[i]) && r.cls == bc::Class::Shared && r.once && s.hasLate && !s.body && !bp::BringsAlong(s, false));
        const auto in = [](const float (&b)[6], const float (&p)[3]) {for (unsigned k = 0; k < 3; ++k) if (p[k] < b[k] || p[k] > b[k + 3]) return false; return true;};
        assert(in(s.here, s.at) && in(s.past, s.late) && !in(s.behind, s.late) && (i == 4 || !in(s.behind, s.at)));      // nobody is fetched away from where the scene sets it down (the climb begins in the shaft it leaves)
        for (unsigned k = i + 1; k < t.togetherCount; ++k) assert(!in(t.togethers[i].behind, t.togethers[k].late) && !in(t.togethers[i].behind, t.togethers[k].at));}
     // Both of its platforms carry whoever stands on them; who is brought along a moment later too. One that falls behind is put back, and the ride ends by its clock.
     const auto& lift = t.togethers[6]; const auto& trolley = t.togethers[7]; assert(lift.rideMs == 19500 && !lift.along && trolley.rideMs == 22800 && trolley.along && !t.togethers[2].rideMs);
     using tp = aimp::together_policy::Ride; const float car[3] = {24.8f, -20.7f, -11.f}, high[3] = {24.8f, -19.6f, -11.f}, out[3] = {23.f, -20.7f, -4.f}, top[3] = {24.8f, -1.8f, -11.f};
     tp r; assert(!r.Step(lift, car, high, 100)); r.Begin(100); assert(!r.Step(lift, out, car, 200) && r.live && r.Step(lift, car, high, 600) && r.Step(lift, high, car, 5000) && r.Step(lift, top, top, 19599) && !r.Step(lift, top, top, 19600) && !r.live);
     r.Begin(100); const float fell[3] = {24.8f, -19.9f, -11.f}, far6[3] = {24.8f, -14.f, -11.f}; assert(r.Step(lift, car, car, 200) && !r.Step(lift, fell, far6, 900) && !r.live);
     const float aboard[3] = {31.8f, 1.f, -58.6f}, on[3] = {20.f, .8f, -65.4f}, behind3[3] = {22.6f, .8f, -63.9f}; r.Begin(100); assert(r.Step(trolley, aboard, aboard, 200) && r.Step(trolley, behind3, on, 9000));
     for (const auto& x : bc::Tables) assert(x.togetherCount <= 16);}      // BeatRelayPhase, been
    {namespace dc = aimp::death_clock; const auto* c = dc::Candidate(0x377DBAF6u, 0x2BFF4DE1u); assert(c && !dc::Candidate(0x377DBAF6u, 1) && !dc::Candidate(1, 0x2BFF4DE1u));
     using dc::Run; using dc::Runs; assert(Runs(*c, true, false, true, 50.f, 0) == Run::Nobody && Runs(*c, true, true, true, 0.f, 0) == Run::Nobody && Runs(*c, false, false, false, 0.f, 0) == Run::Kill);
     const auto* ship = dc::Candidate(0x29C6E0E7u, 0x3BC00EC4u); const auto* core = dc::Candidate(0xC29C22E8u, 0xDE4F553Fu); assert(ship && core && ship->parent == core->parent && ship->again[0] && !core->again[0]);
     assert(Runs(*ship, false, false, false, 0.f, 0) == Run::Kill);                                                             // alone: the game's own
     assert(Runs(*ship, true, true, true, 50.f, 0) == Run::HostSays && Runs(*core, true, true, true, 0.f, 0) == Run::HostSays);      // the friend's clock never counts
     assert(Runs(*ship, true, false, true, 2.f, 0) == Run::Over && Runs(*ship, true, false, false, 50.f, 0) == Run::Over);          // side by side, or nobody knows
     assert(Runs(*ship, true, false, true, 20.f, 0) == Run::Again && Runs(*ship, true, false, true, 20.f, 1) == Run::Again && Runs(*ship, true, false, true, 20.f, 2) == Run::Over);
     assert(Runs(*core, true, false, true, 20.f, 0) == Run::Over);                                                               // the junction's clock has no second start
     const auto* way = dc::Candidate(0x019BD4BFu, 0x3BC00EC4u); assert(way && way->ends == dc::Ends::Script && way->again[0] && dc::kClocks == 4);
     assert(Runs(*way, true, false, true, 0.f, 0) == Run::Again && Runs(*way, true, false, false, 0.f, 0) == Run::Again && Runs(*way, true, false, true, 50.f, 1) == Run::Kill);      // once more, then the script's way
     assert(Runs(*way, true, true, true, 0.f, 0) == Run::Kill && Runs(*way, false, false, false, 0.f, 0) == Run::Kill);          // the friend's leads to the clock whose end is the host's
     const float a[3] = {0, 0, 0}, b[3] = {3.f, 0, 4.f}, n[3] = {NAN, 0, 0}; assert(std::fabs(dc::Apart(a, b) - 5.f) < 1e-4f && dc::Apart(a, n) == 0.f);}
    {using bp::TogetherIn; assert(TogetherIn("1", "SCI_HUB") && TogetherIn("all", "X") && !TogetherIn("0", "SCI_HUB") && !TogetherIn("", "SCI_HUB") && !TogetherIn(nullptr, "X"));
     assert(TogetherIn("ENG_TOWPLATFORM", "ENG_TOWPLATFORM") && TogetherIn("SCI_HUB, ENG_TOWPLATFORM", "ENG_TOWPLATFORM") && TogetherIn("SCI_HUB,ENG_TOWPLATFORM", "SCI_HUB"));
     assert(!TogetherIn("ENG_TOWPLATFORM", "SCI_HUB") && !TogetherIn("ENG_TOWPLATFORM_2", "ENG_TOWPLATFORM") && !TogetherIn("ENG_TOW", "ENG_TOWPLATFORM"));}
    {H h; h.Set(list, 0, 2, Doer::Partner, now); h.Set(list, 0, 2, Doer::Partner, now + 5); assert(h.live == 2);}      // twice is once
    {H h; bc::Hold many[6]; for (unsigned i = 0; i < 6; ++i) many[i] = {i + 1, 10, 100, 0, 0, true};
        for (unsigned i = 0; i < 6; ++i) h.Set(many, i, 1, Doer::Partner, now + i); assert(h.live == 4 && !h.Take(1, 10, 100, false, now + 9) && h.Take(6, 10, 100, false, now + 9));}
}

// The press that takes an exit (tools/trigger-manifest/exits.py): the mission ends between it and the level change, so the friend's is told
// to the host, whose own lift or train then does the same, once, whoever presses first and however far the host is.
// The scenes that go one way only (together.py): shared, once, whoever sets them off; the box is whoever's walks in. Then the way of the one who is brought.
static void Together() {
    namespace tp = aimp::together_policy; namespace tc = aimp::trigger_catalog;
    unsigned scenes = 0;
    for (unsigned n = 0; n < bc::TableCount; ++n) {const auto& t = bc::Tables[n];
        for (unsigned i = 0; i < t.togetherCount; ++i) {const auto& g = t.togethers[i]; ++scenes; assert(g.row < t.count && bp::TogetherOf(t, g.row) == &g && !bp::TogetherOf(t, t.count));
            const auto& r = t.rows[g.row]; assert(r.cls == bc::Class::Shared && r.once && !r.close && !r.open && r.holdCount <= 16);
            assert(g.until == 0xFFFF || (g.until < t.count && g.until != g.row && t.rows[g.until].once)); if (std::strstr(t.rows[g.row].name, "MHQ_LOCKDOWN")) { const float shops[3] = {-48.f, 16.6f, 10.f}; assert(!aimp::together_policy::InDanger(g, shops)); }      // 60 m from it, beside the host: a friend who joins there stays
        if (std::strstr(t.rows[g.row].name, "MHQ_LOCKDOWN")) assert(g.safe && g.until != 0xFFFF && std::strstr(t.rows[g.until].name, "Wall_Generator01.complete"));                       // what ends a scene's `behind` counts once itself
            assert(tp::Inside(g.here, g.at) && (!g.hasLate || (tp::Inside(g.past, g.late) && !tp::Inside(g.behind, g.late))));
            for (unsigned k = i; k < t.togetherCount; ++k) assert(!t.togethers[k].hasLate || !tp::Inside(g.behind, t.togethers[k].late));      // the last scene's place is never before an earlier one's door
            assert(bp::Decide(Side::Client, r, true, false, false, false, true) == Decision::Tell && bp::Decide(Side::Host, r, true, false, false, false, true) == Decision::Relay);
            assert(bp::Decide(Side::Host, r, true, true, false, false, true) == Decision::DropSpent && bp::Decide(Side::Client, r, true, true, false, false, true) == Decision::DropSpent && bp::Decide(Side::Off, r, true, false, false) == Decision::Native);
            for (unsigned k = 0; k < tc::TableCount; ++k) if (!std::strcmp(tc::Tables[k].level, t.level)) for (unsigned v = 0; v < tc::Tables[k].count; ++v) {
                const auto& b = tc::Tables[k].rows[v]; if (b.leaf == r.leaf && b.parent == r.parent) assert(b.cls == tc::Class::P && !b.paired);}}}
    assert(scenes >= 7);
    // Missions 8 to 13: a control on a wall keeps what it does to itself; what lies behind the lift of the control room is over with the main console.
    const auto* power = In("TECH_RND_HZDLAB", "Manual_B_2/Wall_Control_Package_1.Unlocked"); assert(power && power->stepCount == 1 && power->once);
    {const auto& hub = *Level("SCI_HUB"); bool lift = false; for (unsigned i = 0; i < hub.togetherCount; ++i) {const auto& g = hub.togethers[i];
        if (std::strstr(hub.rows[g.row].name, "Trigger_EnterControlRoom")) {lift = true; assert(g.until != 0xFFFF && std::strstr(hub.rows[g.until].name, "Use_Keyboard_TransitMainConsole"));}} assert(lift);}
    const auto* land = In("ENG_TOWPLATFORM", "Platform_Section_1/LandOnElevator.on_entered"); const auto* climb = In("ENG_TOWPLATFORM", "Platform_Section_1/Use_2.used");
    const auto* airlock = In("ENG_TOWPLATFORM", "M33_Pt01/InAirlock.on_entered"); assert(land && climb && climb->holdCount && airlock && airlock->holdCount);
    using tp::Do; using tp::Hold; using tp::Move;
    tp::Bring b; assert(b.Step({1, true}) == Do::Nothing);
    b.Begin(100); assert(b.Step({100, true}) == Do::Run && !b.live);                                                  // there already
    b.Begin(100); assert(b.Step({100, false}) == Do::Place && b.Step({200, true, Hold::None, Move::Busy}) == Do::Nothing);   // in the box, but on no proven floor yet
    assert(b.Step({600, true, Hold::None, Move::Placed}) == Do::Run && !b.live);
    b.Begin(0); uint32_t now = 0; unsigned tries = 0; Do last = Do::Nothing;                                           // no floor: it is tried again, then without it
    for (; now < 60000 && last != Do::RunWithout; now += 33) {last = b.Step({now, false, Hold::None, b.moving ? Move::Failed : Move::Idle}); tries += last == Do::Place;}
    assert(tries == tp::kTries && now < tp::kLimitMs + 200 && !b.live);
    b.Begin(0); assert(b.Step({0, false, Hold::Hard}) == Do::RunWithout);                                             // dead, down, hiding, grabbed
    b.Begin(0); assert(b.Step({0, false, Hold::Soft}) == Do::Nothing && b.Step({1000, false}) == Do::Place);           // it let go of the terminal in time
    b.Begin(0); assert(b.Step({0, false, Hold::Soft}) == Do::Nothing && b.Step({tp::kSoftMs, false, Hold::Soft}) == Do::RunWithout);
    b.Begin(0); assert(b.Step({0, false, Hold::Soft, Move::Idle, true}) == Do::Run);                                   // on the ladder of the same shaft
    b.Begin(0); assert(b.Step({0, false}) == Do::Place && b.Step({100, false, Hold::Hard, Move::Busy}) == Do::RunWithout);   // struck down on the way
    // Beside a partner who has left the scene: a friend who joined again hears of it only now, one who was down is back (3).
    b.Begin(0); assert(b.Step({0, false, Hold::None, Move::Idle, false, true}) == Do::Nothing && b.Step({tp::kWithMs - 1, false, Hold::None, Move::Idle, false, true}) == Do::Nothing);
    assert(b.live && b.Step({tp::kWithMs, false, Hold::None, Move::Idle, false, true}) == Do::RunWithout && !b.live);
    // Side by side when the partner sets it off: its new place is here 33 ms after the word of the scene.
    b.Begin(0); assert(b.Step({0, false, Hold::None, Move::Idle, false, true}) == Do::Nothing && b.Step({33, false, Hold::None, Move::Idle, false, false, true}) == Do::Place);
    // Beyond it, and the partner walks on while this player waits: it is not fetched back. One who walks into the scene itself is in it.
    b.Begin(0); assert(b.Step({0, false, Hold::None, Move::Idle, false, true}) == Do::Nothing && b.Step({700, false}) == Do::Nothing && b.Step({tp::kWithMs, false}) == Do::RunWithout && b.beside);
    b.Begin(0); assert(b.Step({0, false, Hold::None, Move::Idle, false, true}) == Do::Nothing && b.Step({300, true}) == Do::Run);
    b.Begin(0); assert(b.Step({0, false, Hold::Hard, Move::Idle, false, true}) == Do::RunWithout);                     // held: no wait
    b.Begin(0); assert(b.Step({0, false}) == Do::Place && b.Step({100, false, Hold::None, Move::Busy, false, true}) == Do::Nothing);      // on its way already
    b.Begin(0); assert(b.Step({0, false}) == Do::Place && b.Step({400, false, Hold::None, Move::Placed}) == Do::Run);                      // taken out of its way: the same steps, another place
    {const auto scene = [](const char* level, const char* name) -> const bc::Together& { for (const auto& t : bc::Tables) if (!std::strcmp(t.level, level)) for (unsigned i = 0; i < t.togetherCount; ++i) if (std::strstr(t.rows[t.togethers[i].row].name, name)) return t.togethers[i]; std::abort(); };
     for (const auto& t : bc::Tables) for (unsigned i = 0; i < t.togetherCount; ++i) { const auto& g = t.togethers[i]; assert(tp::Inside(g.there, g.at)); for (unsigned k = 0; k < 3; ++k) assert(g.there[k] <= g.here[k] && g.there[k + 3] >= g.here[k + 3]); }
     const auto &fall = scene("ENG_TOWPLATFORM", "FallOffLadder"), &out = scene("ENG_TOWPLATFORM", "Use_2"), &lab = scene("SCI_ANDROIDLAB", "lift_fall"), &lock = scene("ENG_TOWPLATFORM", "InAirlock"), &film = scene("HAB_AIRPORT", "cs12");
     const float onLift[3] = {-19.6f, -9.f, 14.9f}, ladder[3] = {-19.6f, -13.f, 14.2f}, bottom[3] = {-19.5f, -23.9f, 13.6f}, control[3] = {-19.5f, -22.2f, 9.8f}, beside[3] = {-17.f, -22.2f, 8.f}, office[3] = {-19.6f, -5.f, 17.5f}, tunnel[3] = {-47.f, -2.5f, -40.f};
     assert(!tp::With(fall, onLift, ladder) && !tp::With(fall, ladder, bottom) && tp::With(fall, control, beside));       // in the shaft it is fetched, beyond it is not
     assert(!tp::With(out, bottom, control) && !tp::With(out, onLift, control) && tp::With(out, control, beside) && !tp::With(out, tunnel, control) && !tp::With(scene("ENG_TOWPLATFORM", "LandOnElevator"), office, onLift));
     const float exit[3] = {-9.06f, 14.9f, 40.74f}, exitToo[3] = {-11.f, 14.9f, 41.f}, before[3] = {-42.35f, 13.75f, 68.8f}, top[3] = {-42.3f, 14.9f, 65.78f}, farOn[3] = {-42.f, 14.9f, 62.f};
     assert(!tp::Inside(lab.past, exit) && tp::With(lab, exit, exitToo) && !tp::With(lab, before, top) && !tp::With(lab, before, farOn));
     const float door[3] = {22.98f, -21.2f, .9f}, inside[3] = {22.98f, -21.2f, -4.f}, late[3] = {22.98f, -21.2f, -2.9f}; assert(!tp::With(lock, door, inside) && !tp::With(lock, door, late));
     const float gate[3] = {40.f, 3.55f, 20.f}, gateToo[3] = {42.f, 3.55f, 20.f}, filmAt[3] = {19.9f, 3.55f, 20.7f}; assert(tp::With(film, gate, gateToo) && !tp::With(film, gate, filmAt));
     const float ladderAcross[3] = {-42.35f, 13.88f, 68.5f}, besideHost[3] = {-42.43f, 14.82f, 63.37f};      // where it died, and where the host's end puts it
     assert(tp::InDanger(lab, ladderAcross) && !tp::InDanger(lab, besideHost) && !tp::InDanger(lab, top) && !tp::InDanger(lab, exit) && !tp::InDanger(film, filmAt));
     assert(tp::InDanger(fall, onLift) && tp::InDanger(fall, ladder) && !tp::InDanger(fall, control) && tp::InDanger(out, bottom) && !tp::InDanger(out, control) && !tp::InDanger(out, office));
     for (const auto& t : bc::Tables) for (unsigned i = 0; i < t.togetherCount; ++i) { const auto& g = t.togethers[i]; assert(!g.hasLate || !tp::InDanger(g, g.late)); }
     {auto shuts = lab; shuts.safe = true; assert(!tp::InDanger(shuts, ladderAcross));}}          // the same place, were the scene only a door that shuts
    { const float spot[3] = {-19.6f, -23.9f, 14.4f}, on[3] = {-19.583f, -23.872f, 14.474f}, aside[3] = {-19.6f, -23.9f, 15.5f}, above[3] = {-19.6f, -9.f, 14.4f};
      assert(tp::Taken(spot, on) && !tp::Taken(spot, aside) && !tp::Taken(spot, above)); }                             // the host at the foot of the shaft, a step aside, on the lift's roof
    tp::Late l; l.Begin(); assert(l.Step({0, false, Hold::Hard, Move::Idle, false, true}) == Do::Nothing && l.live && l.Step({10, false, Hold::None, Move::Idle, false, true}) == Do::Nothing && !l.live);
    l.Begin(1000, tp::kJoinedMs); assert(l.Step({1000, false}) == Do::Nothing && l.Step({1000 + tp::kJoinedMs - 1, false}) == Do::Nothing && l.Step({1000 + tp::kJoinedMs, false}) == Do::Place);   // joined after the scene: not at once
    l.Begin(1000, tp::kJoinedMs); assert(l.Step({1200, false}) == Do::Nothing && l.Step({1400, false, Hold::None, Move::Idle, false, true}) == Do::Nothing && l.live);
    assert(l.Step({1400 + tp::kBesideMs, false, Hold::None, Move::Idle, false, true}) == Do::Nothing && !l.live);      // the copy has arrived: it stands beside it, wherever that one goes next
    l.Begin(1000, tp::kJoinedMs); assert(l.Step({1100, false, Hold::None, Move::Idle, false, true}) == Do::Nothing && l.Step({1000 + tp::kJoinedMs, false}) == Do::Place);    // it had not: the partner is behind the scene
    l.Begin(); assert(l.Step({0, false, Hold::Soft}) == Do::Nothing && l.Step({100, false}) == Do::Place);                     // it closed the terminal
    l.Begin(); for (now = 0; now < 600000; now += 1000) assert(l.Step({now, false, Hold::Hard}) == Do::Nothing);   // as long as it hides
    assert(l.live && l.Step({now, false}) == Do::Place && l.Step({now + 500, false, Hold::None, Move::Placed}) == Do::Nothing && !l.live);
    l.Begin(); tries = 0; for (now = 0; now < 200000; now += 100) tries += l.Step({now, false, Hold::None, l.moving ? Move::Failed : Move::Idle}) == Do::Place;
    assert(l.live && tries > 25 && tries < 40);                                                                       // never given up, but not without pause
    l.Begin(); assert(l.Step({0, true}) == Do::Nothing && !l.live);                                                   // it stands beside its partner already
}
// What a level shows once when a player walks in (moments.py): at once for the walker, over the link for the other one, never twice, never with the other one's body.
static void Moments() {
    namespace tc = aimp::trigger_catalog; namespace fa = aimp::friend_acts;
    unsigned all = 0, stories = 0;
    for (const auto& t : bc::Tables) {
        const tc::Table* boxes = nullptr; for (unsigned i = 0; i < tc::TableCount; ++i) if (!std::strcmp(tc::Tables[i].level, t.level)) boxes = &tc::Tables[i];
        assert(boxes && t.shutCount <= 4);                                                            // beat_relay.cpp roomShut
        for (unsigned i = 0; i < t.momentCount; ++i) {const auto& m = t.moments[i]; ++all; stories += m.story; assert(m.row < t.count); const auto& r = t.rows[m.row];
            assert(bp::MomentOf(t, m.row) == &m && !bp::TogetherOf(t, m.row) && r.cls == bc::Class::Shared && r.once && !r.close && !r.open && !r.stepCount);
            bool box = false; for (unsigned k = 0; k < boxes->count; ++k) if (boxes->rows[k].leaf == r.leaf && boxes->rows[k].parent == r.parent) {box = true; assert(boxes->rows[k].cls == tc::Class::P && !boxes->rows[k].paired);}
            assert(box && (m.story ? m.seenLeaf && fa::OfBeat(r.leaf, r.key) == fa::Explosion : !m.seenLeaf && !r.holdCount && m.told[0] == 0xFFFF && !fa::OfBeat(r.leaf, r.key)));
            for (unsigned k = 0; k < 2; ++k) if (m.told[k] != 0xFFFF) {const auto& x = t.rows[m.told[k]]; assert(x.cls == bc::Class::Taken && x.once && x.stepCount && m.toldMs[k] && bp::ToldOf(t, m.told[k]) == &m && fa::OfBeat(x.leaf, x.key) == fa::Explosion);}
            // Whoever walks in has it at once; it counts once for both.
            assert(bp::Decide(Side::Host, r, true, false, false, false, true) == Decision::Relay && bp::Decide(Side::Client, r, true, false, false, false, true) == Decision::Tell);
            assert(bp::Decide(Side::Client, r, true, true, false, false, true) == Decision::DropSpent && bp::Decide(Side::Host, r, true, true, false, false, true) == Decision::DropSpent);
            assert(bp::Decide(Side::Off, r, true, false, false, false, true) == Decision::Native && bp::Decide(Side::Client, r, true, true, true, false, true) == Decision::Replay);
            const float beside[3] = {m.at[0] + 6.f, m.at[1], m.at[2]}, away[3] = {m.at[0], m.at[1], m.at[2] + bp::kSeenM + 1.f};
            assert(bp::PlayMoment(m, false, false, beside) == bp::Play::Run && bp::PlayMoment(m, true, false, beside) == bp::Play::Had);
            assert(bp::PlayMoment(m, false, false, away) == (m.story ? bp::Play::Run : bp::Play::Far) && bp::PlayMoment(m, false, false, nullptr) == (m.story ? bp::Play::Run : bp::Play::Far));
            assert(bp::PlayMoment(m, false, true, beside) == (m.story ? bp::Play::Run : bp::Play::Had)); }
        for (unsigned i = 0; i < t.shutCount; ++i) assert(bp::MomentOf(t, t.shuts[i].row) && bp::MomentOf(t, t.shuts[i].row)->story); }
    assert(all == 20 && stories == 1);
    // The security post of mission 14.2: the walker lies in the lobby, whose shutters stay open while the other one is not in it.
    const auto& hub = *Level("TECH_HUB"); const auto* blast = In("TECH_HUB", "M14_Pt02/TriggerExplosion.on_entered"); assert(blast && blast->holdCount >= 3 && hub.shutCount == 1);
    const auto* m = bp::MomentOf(hub, unsigned(blast - hub.rows)); assert(m && m->story && m->told[0] != 0xFFFF && m->told[1] != 0xFFFF);
    const float down[3] = {2.14f, 17.25f, -2.01f}, lobby[3] = {6.6f, 16.8f, -5.6f}, north[3] = {4.5f, 16.8f, 12.f}, east[3] = {20.f, 17.8f, -1.f}, lever[3] = {-0.56f, 17.1f, -16.4f};
    const auto& s = hub.shuts[0]; assert(bp::ShutsNow(s, down, lobby) && bp::ShutsNow(s, lobby, lever) && !bp::ShutsNow(s, down, north) && !bp::ShutsNow(s, east, down) && !bp::ShutsNow(s, down, nullptr));
    assert(hub.loudCount == 3); for (unsigned i = 0; i < 3; ++i) {const auto& l = hub.louds[i]; assert(l.row == s.row && l.stepCount >= 3 && l.stepFirst + l.stepCount <= hub.stepCount);
        assert(!bp::Spared(l, true, lobby) && bp::Spared(l, true, north) && bp::Spared(l, true, nullptr) && !bp::Spared(l, false, north));}
    assert(!bp::ToldLate(0, 99999, 8000) && !bp::ToldLate(1000, 8999, 8000) && bp::ToldLate(1000, 9000, 8000) && bp::ToldLate(0xFFFFFF00u, 8000, 8000));
    // The pipes of the Solace shut the way 8 s after each player's own entry: never the other one's business.
    for (const char* own : {"CorridorHub_Explosion.on_entered", "MedicalRoom_DoorExplosion.on_entered", "Second_Explosion_Exit.on_entered"}) assert(!In("SOLACE", own));
    assert(In("SOLACE", "FirstSmallCorridor_Explosion.on_entered") && !Level("ENG_TOWPLATFORM")->momentCount);
}

static void Exits() {
    unsigned presses = 0, missions = 0, shuttles = 0;
    for (const auto& t : bc::Tables) {
        assert(t.exitCount <= bc::ExitCapacity);
        for (unsigned i = 0; i < t.exitCount; ++i) {
            const auto& x = t.exits[i]; assert(x.exit && x.leaf && x.parent && x.sign && x.rest && bp::FindExit(t, x.exit) == &x);
            assert(!i || t.exits[i - 1].exit < x.exit);
            if (x.leaf == 0x092B9F00u && x.press != 0xFFFF) {assert(!x.fires && std::strstr(t.rows[x.press].name, "_AmbulanceShuttle_Animated_1.")); ++shuttles; continue;}
            if (x.press == 0xFFFF) {++missions; assert(!x.fires && x.leaf == 0x092B9F00u); continue;}
            ++presses; assert(x.press < t.count && t.rows[x.press].cls == bc::Class::Exit);
        }
        for (unsigned i = 0; i < t.count; ++i) if (t.rows[i].cls == bc::Class::Exit) {
            const auto& r = t.rows[i]; assert(r.stepCount && r.holdCount && !r.close && !r.open && !r.once);
            assert(r.leaf == 0xA7DC79E7u || r.leaf == 0x641B4253u || r.leaf == 0xA24BB9BBu ||      // the panel's two ways, a train's box
                   r.leaf == 0x88C5E0D7u || r.leaf == 0x602DDC59u);                                 // the two shuttles
            for (unsigned h = 0; h < r.holdCount; ++h) assert(t.holds[r.holdFirst + h].always && !t.holds[r.holdFirst + h].stepCount);
            assert(bp::Decide(Side::Client, r, true, false, false) == Decision::Tell && bp::Decide(Side::Host, r, true, false, false) == Decision::Keep);
            assert(bp::Decide(Side::Host, r, true, true, false) == Decision::DropSpent);            // the friend was first: not twice
            assert(bp::Decide(Side::Client, r, true, true, false) == Decision::Keep && bp::Decide(Side::Off, r, true, true, false, true) == Decision::Keep);
            assert(!bp::Drops(Decision::Keep) && bp::Decide(Side::Host, r, true, true, true) == Decision::Replay);
        }
        assert(!bp::FindExit(t, 0) && !bp::FindExit(t, 1));
    }
    assert(presses == 57 && missions == 6 && shuttles == 2);                                         // two of the missions out of the flashback
    // TECH_COMMS' way to TECH_HUB. The panel's end closes the doors and ends mission 7.1, the box goes dead, the button is held.
    const auto& comms = *Level("TECH_COMMS"); const auto* way = bp::FindExit(comms, 0x951BA464u); assert(way && way->press != 0xFFFF && way->fires);
    const auto& press = comms.rows[way->press]; assert(press.leaf == 0xA7DC79E7u && press.stepCount == 3 && press.holdCount == 2);
    assert(!comms.steps[press.stepFirst].fires && comms.steps[press.stepFirst + 1].fires && comms.steps[press.stepFirst + 2].fires);
    assert(bp::SwitchBegins(comms, 0x0FA91038u, 0x0FF02876u, 0x951BA464u) && !bp::SwitchBegins(comms, 0x0FA91038u, 0x0FF02876u, 0xF14AA54Bu));   // the exit's script runs: no press on top
    assert(!bp::SwitchBegins(comms, 0x0FA91038u, 1, 0x951BA464u) && !bp::SwitchBegins(comms, 0x95B96436u, 0x0FF02876u, 0x951BA464u));
    assert(!bp::FindExit(comms, 0xF14AA54Bu));                                                       // the lift inside the level is lift_rides' own
    // A train that stays in its level: only what the level is told of the ride, to the other game whoever rides.
    const auto* pent = In("HAB_CORPORATEPENT", "Suicide_Barriers02/UTB_Transition.on_use"); assert(pent && pent->cls == bc::Class::Taken && !pent->once && pent->stepCount == 1);
    // The host's own hand at the panel when the friend's press was there first: its press is dropped, so its use has to be ended for it. Nobody else's is.
    for (const auto side : {Side::Off, Side::Host, Side::Client}) for (const auto cls : {bc::Class::Host, bc::Class::Shared, bc::Class::Taken, bc::Class::Exit})
        for (const auto d : {Decision::Native, Decision::Keep, Decision::Tell, Decision::DropSpent, Decision::Replay})
            assert(bp::EndsOwnUse(side, cls, d) == (side == Side::Host && cls == bc::Class::Exit && d == Decision::DropSpent));
    assert(bp::PanelInteraction(0x4334CC5Fu) && bp::PanelInteraction(0xA4F8EA9Du) && !bp::PanelInteraction(0) && !bp::PanelInteraction(0xE7657DC4u));   // not a call button's
    assert(!bp::ExitPressed(0, 5) && bp::ExitPressed(100, 100 + bp::kExitMs - 1) && !bp::ExitPressed(100, 100 + bp::kExitMs));
    assert(!bp::ExitLate(false, bp::kExitBehindMs - 1, UINT32_MAX) && bp::ExitLate(false, bp::kExitBehindMs, bp::kExitPressMs) && bp::ExitLate(false, bp::kExitBehindMs, UINT32_MAX));
    assert(!bp::ExitLate(false, bp::kExitBehindMs + 100, 4100) && !bp::ExitLate(true, bp::kExitBehindMs, UINT32_MAX) && bp::ExitLate(true, bp::kExitWholeMs, bp::kExitWholeMs));   // after a lag
}

int main() {
    OwnPlayer(); Catalog(); Wire(); Decisions(); Devices(); DeviceLog(); LiftArrivals(); Parts(); Storm(); Once(); Walks(); Joins(); SpentBefore(); Restored(); Requests(); Together(); Moments(); Exits();
    std::puts("beat_relay: ok");
}