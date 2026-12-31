#include "game/trigger_policy.h"
#include "game/story_gate_catalog.h"
#include "game/story_gates.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <utility>

using namespace aimp::trigger_policy;
namespace tc = aimp::trigger_catalog;

static Decision Run(Side side, const tc::Row* row, Role role, bool enter, uint8_t& occupancy, bool replay = false) {
    Input in; in.side = side; in.row = row; in.role = role; in.enter = enter; in.replay = replay;
    return Decide(in, occupancy);
}
static const tc::Row* ByName(const char* tail, tc::Class cls) {
    for (unsigned i = 0; i < tc::Count; ++i) {
        const auto& r = tc::Rows[i];
        const size_t n = std::strlen(r.name), m = std::strlen(tail);
        if (r.cls == cls && n >= m && !std::strcmp(r.name + n - m, tail)) return &r;
    }
    return nullptr;
}

// What a friend is owed of the volumes that fired while it loaded (trigger_policy.h Fired).
static void Owed() {
    using namespace aimp::trigger_policy; namespace tc = aimp::trigger_catalog;
    const auto take = [](auto& f) {unsigned n = 0, first = 0; while (f.Owed()) {const auto e = f.Take(); if (!n++) first = e;} return n * 100 + first;};
    {Fired<unsigned, 8> f; f.Add(1); f.Add(2); f.Image(); f.Add(3); f.Add(4); f.Admit(); f.Add(5); assert(take(f) == 303 && !f.Owed());
        f.Add(6); assert(take(f) == 106);                                                   // live
        f.Admit(); assert(!f.Owed());                                                       // admitted again without a load: nothing twice
        f.Add(7); f.Image(); f.Add(8); f.Image(); f.Add(9); f.Admit(); assert(take(f) == 109);} // the newest image counts
    {Fired<unsigned, 8> f; assert(f.Anew()); f.Add(1); f.Admit(); assert(!f.Anew()); f.Add(2); assert(!f.Anew() && take(f) == 102);   // the same friend all along
        f.Add(3); f.Image(); assert(f.Anew()); f.Add(4); f.Admit(); assert(take(f) == 104 && !f.Anew());                          // a change of clothes: 3 is in the image
        f.Forget(); assert(f.Anew()); f.Add(5); f.Admit(); assert(!f.Owed());}                                                    // both loaded the next level
    {Fired<unsigned, 8> f; f.Add(1); f.Admit(); assert(!f.Owed());}                         // one common load: each ran its own
    {Fired<unsigned, 8> f; f.Image(); f.Add(1); f.Forget(); f.Add(2); f.Admit(); assert(!f.Owed());}   // another world
    {Fired<unsigned, 8> f; f.Image(); for (unsigned i = 1; i <= 11; ++i) f.Add(i); f.Admit(); assert(take(f) == 804 && f.lost == 3);}
    tc::Row s{1, 2, tc::Kind::PTB, tc::Class::S, false, ""}, sp = s, h = s; sp.cls = tc::Class::SP; h.cls = tc::Class::H;
    assert(OwedLater(&s, Role::Local, Decision::Native, true) && !OwedLater(&s, Role::Local, Decision::DropOccupied, true));
    assert(!OwedLater(&s, Role::Npc, Decision::Native, true) && !OwedLater(&sp, Role::Local, Decision::Native, true) && !OwedLater(&h, Role::Local, Decision::Native, true));
}

// A box that shuts the way behind a player waits for the second one, whoever comes first.
static void Both() {
    using namespace aimp::trigger_policy; namespace tc = aimp::trigger_catalog;
    const tc::Row b{1, 2, tc::Kind::PTB, tc::Class::B, false, ""};
    for (const Role first : {Role::Local, Role::Copy}) {
        const Role second = first == Role::Local ? Role::Copy : Role::Local; uint8_t in = 0;
        assert(Run(Side::Host, &b, first, true, in) == Decision::DropWaitsForBoth && Run(Side::Host, &b, first, true, in) == Decision::DropWaitsForBoth);
        assert(Run(Side::Host, &b, second, true, in) == Decision::PassRelay);}
    uint8_t in = 0; assert(Run(Side::Off, &b, Role::Local, true, in) == Decision::Native && Run(Side::Client, &b, Role::Local, true, in) == Decision::DropClientNative);
    assert(ReplaySubject(tc::Class::B, 0) == Subject::Own && Drops(Decision::DropWaitsForBoth));
    // One with an exit output (the airlock of mission 30) waits until both STAND in it, and hears of the way out when both have left.
    const tc::Row air{1, 2, tc::Kind::PTB, tc::Class::B, true, ""};
    const auto host = [&](Role who, bool enter, uint8_t& o) { return Run(Side::Host, &air, who, enter, o); };
    for (const Role a : {Role::Local, Role::Copy}) {
        const Role z = a == Role::Local ? Role::Copy : Role::Local; uint8_t o = 0;
        assert(host(a, true, o) == Decision::DropWaitsForBoth && host(a, false, o) == Decision::DropWaitsForBoth && o == 0);     // in and out again: nothing
        assert(host(z, true, o) == Decision::DropWaitsForBoth && host(a, true, o) == Decision::PassRelay);                        // the first is gone, that did not count
        assert(host(a, false, o) == Decision::DropOccupied && host(a, true, o) == Decision::DropOccupied);                        // turned already: not twice
        assert(host(z, false, o) == Decision::DropOccupied && host(a, false, o) == Decision::PassRelay && o == 0);
        assert(host(a, true, o) == Decision::DropWaitsForBoth);}                                                                  // and the way back again
    uint8_t o = 0; assert(Run(Side::Off, &air, Role::Local, true, o) == Decision::Native && host(Role::Local, false, o) == Decision::PassRelay && o == 0);   // it turned for the host alone; a friend joins meanwhile
    assert(host(Role::Local, true, o) == Decision::DropWaitsForBoth && Run(Side::Off, &air, Role::Local, false, o) == Decision::DropWaitsForBoth && o == 0);   // it waited, the friend is gone: no way out without a way in
    assert(Run(Side::Off, &air, Role::Local, true, o) == Decision::Native && Run(Side::Off, &air, Role::Local, false, o) == Decision::Native);
    for (uint8_t in : {0, 1, 2, 3, 4, 5, 6, 7}) {uint8_t now = in; assert(BothAlone(true, now) == (in == 1) && now == (in == 1 ? 5 : in)); now = in; assert(!BothAlone(false, now) && now == in);}   // the friend is gone: it turns for who waits
    assert(Run(Side::Client, &air, Role::Local, false, o) == Decision::DropClientNative && host(Role::Npc, true, o) == Decision::Pass);
}

// Boxes the friend's walk through was lost on, and who answers for "the player" beside Axel.
static void LostActs() {
    using namespace aimp::trigger_policy; namespace tc = aimp::trigger_catalog; namespace gc = aimp::story_gate_catalog;
    const auto* comms = &tc::Tables[0]; unsigned m30 = 0, native = 0, both = 0;
    for (unsigned i = 0; i < comms->count; ++i) if (comms->rows[i].parent == 0x84D870A9u) {
        const auto& r = comms->rows[i]; ++m30; native += r.cls == tc::Class::Native; both += r.cls == tc::Class::B;
        assert(r.cls != tc::Class::SP && (r.cls != tc::Class::B || r.paired)); }
    assert(m30 == 69 && native == 2 && both == 2);                             // the two are places other nodes read
    for (unsigned t = 0; t < tc::TableCount; ++t) if (!std::strcmp(tc::Tables[t].level, "TECH_HUB")) {
        const auto* fire = Find(tc::Tables[t], 0x5E3712E9u, 0xEFD4F4D9u); assert(fire && fire->cls == tc::Class::P && !fire->paired); }     // its output is a beat for both (beat_catalog.h Moment)
    // What strikes whoever walks in strikes nobody else: M21's lift shaft and the electric floor hurt the host for the friend's fall (volumes.py hurts_who_enters).
    for (unsigned t = 0; t < tc::TableCount; ++t) if (!std::strcmp(tc::Tables[t].level, "SCI_ANDROIDLAB")) for (const auto& p : {std::pair{0xCDABBB7Eu, 0xBF691DEEu}, {0xE1287636u, 0x30B2F915u}, {0x95365F74u, 0x74780CFBu}}) {
        const auto* pit = Find(tc::Tables[t], p.first, p.second); uint8_t o = 0; assert(pit && pit->cls == tc::Class::P);
        assert(Run(Side::Host, pit, Role::Copy, true, o) == Decision::DropCopyPresentation && Run(Side::Client, pit, Role::Local, true, o) == Decision::Pass); }
    // A fire burns THE player of the machine, whoever walked in: neither game's copy may set it off, the androids still burn on both.
    unsigned fires = 0;
    for (unsigned t = 0; t < tc::TableCount; ++t) for (unsigned i = 0; i < tc::Tables[t].count; ++i) { const auto& r = tc::Tables[t].rows[i]; if (!std::strstr(r.name, "/Fire_Volume") || r.leaf != 0xB184869Eu) continue;
        uint8_t o = 0; ++fires; assert(r.cls == tc::Class::P);
        for (auto side : {Side::Host, Side::Client}) assert(Run(side, &r, Role::Copy, true, o) == Decision::DropCopyPresentation && Run(side, &r, Role::Copy, false, o) == Decision::DropCopyPresentation &&
            Run(side, &r, Role::Local, true, o) == Decision::Pass && !Drops(Run(side, &r, Role::Npc, true, o))); }
    assert(fires >= 36);
    for (const auto& t : gc::Tables) { const bool axel = !std::strcmp(t.level, "HAB_AIRPORT"); assert(t.count == (axel ? 20u : !std::strcmp(t.level, "TECH_COMMS") ? 6u : 0u));
        for (unsigned i = 0; axel && i < t.count; ++i) assert(t.rows[i].parent == 0x5F472BEBu && t.rows[i].anchorCount == 2); }
}

int main() {
    Both(); LostActs(); Owed();
    // Catalog: sorted, unique, and the census targets resolve.
    assert(tc::Count == 955);
    for (unsigned i = 1; i < tc::Count; ++i) {
        const auto& a = tc::Rows[i - 1]; const auto& b = tc::Rows[i];
        assert(a.leaf < b.leaf || (a.leaf == b.leaf && a.parent < b.parent));
    }
    const auto* tut = Find(0xF829C052u, 0x7BA207BCu);
    assert(tut && tut->cls == tc::Class::S && tut->kind == tc::Kind::PTB && !tut->paired && std::strstr(tut->name, "MotionTracker_Tut"));
    assert(!Find(0xF829C052u, 0x7BA207BDu) && !Find(0, 0) && !Find(0xFFFFFFFFu, 0xFFFFFFFFu));
    const auto* cctv = Find(0x9B54A215u, 0x7BA207BCu);
    assert(cctv && cctv->cls == tc::Class::S);
    for (unsigned i = 0; i < tc::Count; ++i) assert(Find(tc::Rows[i].leaf, tc::Rows[i].parent) == &tc::Rows[i]);

    // Pair hashing (retail 4BF3D0): the corridor Joe B360341C/8065D711 and
    // MotionTracker_Tut under TECH_Comms / MISSIONS_Comms_2 / M07_Pt1.
    const uint32_t joe[] = {0x4AF05BFEu, 0x7560F209u, 0x6B437243u, 0x03B98110u, 0x1571CE30u, 0xB360341Cu};
    uint32_t pair[2]{};
    assert(PathPair(joe, 6, pair) && pair[0] == 0xB360341Cu && pair[1] == 0x8065D711u);
    const uint32_t box[] = {0x4AF05BFEu, 0x7560F209u, 0x6B437243u, 0xF829C052u};
    assert(PathPair(box, 4, pair) && pair[0] == 0xF829C052u && pair[1] == 0x7BA207BCu);
    assert(!PathPair(box, 1, pair));

    uint8_t occ = 0;
    // Off / unknown / unreviewed: retail.
    assert(Run(Side::Off, tut, Role::Copy, true, occ) == Decision::Native);
    assert(Run(Side::Host, nullptr, Role::Copy, true, occ) == Decision::Native);
    const auto* native = ByName("Trigger_Lift_Objective", tc::Class::Native);
    assert(native && Run(Side::Client, native, Role::Copy, true, occ) == Decision::Native);
    // Replay token always passes.
    assert(Run(Side::Client, tut, Role::Local, true, occ, true) == Decision::Replay);

    // S: host native + relay for both players; NPC subjects pass unrelayed; client drops all native.
    assert(Run(Side::Host, tut, Role::Local, true, occ) == Decision::PassRelay);
    assert(Run(Side::Host, tut, Role::Copy, true, occ) == Decision::PassRelay);
    assert(Run(Side::Host, tut, Role::Npc, true, occ) == Decision::Pass);
    const Role all[] = {Role::Local, Role::Copy, Role::Npc, Role::Other};
    for (Role r : all) assert(Run(Side::Client, tut, r, true, occ) == Decision::DropClientNative);
    assert(occ == 0);   // unpaired volumes never count occupancy

    // P: the copy never drives presentation, on either machine.
    const auto* prompt = ByName("PlayerTriggerBox_2", tc::Class::P);
    assert(prompt);
    assert(Run(Side::Host, prompt, Role::Copy, true, occ) == Decision::DropCopyPresentation);
    assert(Run(Side::Client, prompt, Role::Copy, false, occ) == Decision::DropCopyPresentation);
    assert(Run(Side::Host, prompt, Role::Local, true, occ) == Decision::Pass);
    assert(Run(Side::Client, prompt, Role::Local, true, occ) == Decision::Pass);

    // SP: host-led (the reviewed level has none any more; ENG_TOWPLATFORM keeps one that nothing turns on).
    auto led = *ByName("Trigger_No_Entry_to_internal_comms", tc::Class::SE); led.cls = tc::Class::SP; const auto* convo = &led;
    assert(Run(Side::Host, convo, Role::Local, true, occ) == Decision::PassRelay);
    assert(Run(Side::Host, convo, Role::Copy, true, occ) == Decision::DropCopyHostLed);
    assert(Run(Side::Client, convo, Role::Local, true, occ) == Decision::DropClientNative);
    // SS, the gate of a host scene (M07 Trigger_AandHSpawn -> M07_Scene01, scene_catalog.h): with [net] scene_relay
    // either player leads it (S: native + relay on the host, the client replays); off it is exactly SP.
    {const auto* gate = Find(0x5C296111u, 0x7BA207BCu);
     assert(gate && gate->cls == tc::Class::SS && !gate->paired && std::strstr(gate->name, "Trigger_AandHSpawn"));
     unsigned ss = 0;
     for (unsigned i = 0; i < tc::Count; ++i) ss += tc::Rows[i].cls == tc::Class::SS;
     assert(ss == 1);
     auto RunScene = [&](Side side, Role role, bool scenes) {
         Input in; in.side = side; in.row = gate; in.role = role; in.scenes = scenes; return Decide(in, occ);
     };
     assert(RunScene(Side::Host, Role::Copy, true) == Decision::PassRelay && RunScene(Side::Host, Role::Local, true) == Decision::PassRelay);
     assert(RunScene(Side::Host, Role::Npc, true) == Decision::Pass);
     assert(RunScene(Side::Client, Role::Local, true) == Decision::DropClientNative);
     assert(RunScene(Side::Host, Role::Copy, false) == Decision::DropCopyHostLed && RunScene(Side::Host, Role::Local, false) == Decision::PassRelay);
     assert(RunScene(Side::Client, Role::Local, false) == Decision::DropClientNative);
     assert(Effective(tc::Class::SS, false, true) == tc::Class::S && Effective(tc::Class::SS, true, false) == tc::Class::SP);
     assert(Effective(tc::Class::L, false, false) == tc::Class::P && Effective(tc::Class::L, true, false) == tc::Class::L);
     assert(ReplaySubject(Effective(tc::Class::SS, false, true), 0) == Subject::HostCopy);
     assert(!std::strcmp(ClassName(tc::Class::SS), "SS"));
     assert(occ == 0);}
    // SE: the story gate answers the nearer player (story_gates.cpp), so either player starts it on the
    // host and both are relayed (the client replays with its own player); knob off = SP.
    const auto* desk = ByName("M07_Pt1/Trigger_Front_desk_convo", tc::Class::SE);
    const auto* corridor = ByName("M07_Pt1/Trigger_Corridor_convo", tc::Class::SE);
    assert(desk && corridor && !desk->paired && !corridor->paired);
    // The reception's talks begin for whoever comes first, and end when both have walked on.
    assert(ByName("M07_Pt1/Trigger_RIP_0100", tc::Class::SE) && ByName("M07_Pt1/Trigger_No_Entry_to_internal_comms", tc::Class::SE));
    {const auto* stop = ByName("M07_Pt1/Trigger_Stop_Front_desk_convo", tc::Class::B); uint8_t here = 0; assert(stop && ByName("M07_Pt1/Trigger_Stop_Corridor_convo", tc::Class::B));
     assert(Run(Side::Host, stop, Role::Local, true, here) == Decision::DropWaitsForBoth && Run(Side::Host, stop, Role::Copy, true, here) == Decision::PassRelay);}
    {Input in; in.side = Side::Host; in.row = ByName("M07_Pt1/Trigger_No_Entry_to_internal_comms", tc::Class::SE); in.role = Role::Copy; assert(Decide(in, occ) == Decision::PassRelay);
     in.talks = false; assert(Decide(in, occ) == Decision::DropCopyHostLed); in.role = Role::Local; assert(Decide(in, occ) == Decision::PassRelay); in.row = desk; in.role = Role::Copy; assert(Decide(in, occ) == Decision::PassRelay);}
    unsigned se = 0;
    for (unsigned i = 0; i < tc::Count; ++i) se += tc::Rows[i].cls == tc::Class::SE;
    assert(se == 4);
    assert(Run(Side::Host, desk, Role::Local, true, occ) == Decision::PassRelay);
    assert(Run(Side::Host, desk, Role::Copy, true, occ) == Decision::PassRelay);
    assert(Run(Side::Host, desk, Role::Npc, true, occ) == Decision::Pass);
    for (Role r : all) assert(Run(Side::Client, desk, r, true, occ) == Decision::DropClientNative);
    {Input in; in.side = Side::Host; in.row = desk; in.role = Role::Copy; in.either = false;
     assert(Decide(in, occ) == Decision::DropCopyHostLed);}
    assert(occ == 0);
    assert(ReplaySubject(tc::Class::SE, 1) == Subject::Own && ReplaySubject(tc::Class::SE, 0) == Subject::Own);
    assert(!std::strcmp(ClassName(tc::Class::SE), "SE"));
    // The story gates those volumes start (story_gate_catalog.h): M07_Pt1 VariableThePlayer entities,
    // sorted, one or two NPC anchors each (front desk 21052983, corridor 8065D711, checkpoint 4E04F71A).
    {namespace gc = aimp::story_gate_catalog;
     assert(gc::Count == 6);
     unsigned desk = 0, corridor = 0, checkpoint = 0;
     for (unsigned i = 0; i < gc::Count; ++i) {
         const auto& r = gc::Rows[i];
         assert(r.parent == 0x7BA207BCu && r.anchorCount >= 1 && r.anchorCount <= 2 && std::strstr(r.name, "VariableThePlayer_"));
         if (i) assert(gc::Rows[i - 1].leaf < r.leaf);
         assert(!Find(r.leaf, r.parent));   // not a volume
         for (unsigned a = 0; a < r.anchorCount; ++a) {
             assert(r.anchors[a].leaf == 0xB360341Cu);
             desk += r.anchors[a].parent == 0x21052983u; corridor += r.anchors[a].parent == 0x8065D711u;
             checkpoint += r.anchors[a].parent == 0x4E04F71Au;
         }
     }
     assert(desk == 2 && corridor == 3 && checkpoint == 1);
     // Nearer player with 0.5 m hysteresis.
     assert(!aimp::StoryGateCopyNearer(false, 2.0f, 1.8f) && aimp::StoryGateCopyNearer(false, 2.0f, 1.4f));
     assert(aimp::StoryGateCopyNearer(true, 1.8f, 2.0f) && !aimp::StoryGateCopyNearer(true, 1.4f, 2.0f));
     assert(aimp::StoryGateCopyNearer(false, 1e30f, 40.0f));}
    // H and N: host native, client drops.
    const auto* spawn = ByName("Trigger_Spawn_Upstairs_Droids", tc::Class::H);
    assert(spawn && Run(Side::Host, spawn, Role::Copy, true, occ) == Decision::Pass);
    assert(Run(Side::Client, spawn, Role::Local, true, occ) == Decision::DropClientNative);
    const tc::Row* npcBox = nullptr;
    for (unsigned i = 0; i < tc::Count; ++i) if (tc::Rows[i].cls == tc::Class::N) { npcBox = &tc::Rows[i]; break; }
    assert(npcBox && npcBox->kind == tc::Kind::Box);
    assert(Run(Side::Host, npcBox, Role::Npc, true, occ) == Decision::Pass && Run(Side::Client, npcBox, Role::Npc, true, occ) == Decision::DropClientNative);

    // Paired H (VentTraversalMarker: on_entered close, on_exited open): first in, last out on the host.
    const tc::Row* vent = nullptr;
    for (unsigned i = 0; i < tc::Count; ++i) if (tc::Rows[i].cls == tc::Class::H && tc::Rows[i].paired && std::strstr(tc::Rows[i].name, "VentTraversalMarker")) { vent = &tc::Rows[i]; break; }
    assert(vent);
    occ = 0;
    assert(Run(Side::Host, vent, Role::Local, true, occ) == Decision::Pass && occ == 1);
    assert(Run(Side::Host, vent, Role::Copy, true, occ) == Decision::DropOccupied && occ == 3);
    assert(Run(Side::Host, vent, Role::Local, false, occ) == Decision::DropOccupied && occ == 2);   // the copy is still underneath
    assert(Run(Side::Host, vent, Role::Npc, false, occ) == Decision::Pass && occ == 2);             // NPCs never count
    assert(Run(Side::Host, vent, Role::Copy, false, occ) == Decision::Pass && occ == 0);           // last one out reopens
    assert(Run(Side::Host, vent, Role::Copy, false, occ) == Decision::Pass && occ == 0);           // exit never seen entering: retail
    assert(Run(Side::Host, vent, Role::Copy, true, occ) == Decision::Pass && occ == 2);
    assert(Run(Side::Host, vent, Role::Copy, true, occ) == Decision::DropOccupied && occ == 2);    // a repeated enter of the same player

    // The friend's game drops out while both stand in it (mission 2's fall): its copy leaves without a session, and the script
    // hears nothing while the host is still there. The count goes on through it, and through the friend's return.
    const tc::Row* zone = nullptr;
    for (unsigned t = 0; t < tc::TableCount && !zone; ++t) zone = Find(tc::Tables[t], 0x2FF239BEu, 0x5F472BEBu);
    assert(zone && zone->cls == tc::Class::S && zone->paired);
    occ = 0;
    assert(Run(Side::Host, zone, Role::Local, true, occ) == Decision::PassRelay && Run(Side::Host, zone, Role::Copy, true, occ) == Decision::DropOccupied && occ == 3);
    assert(Run(Side::Off, zone, Role::Copy, false, occ) == Decision::DropOccupied && occ == 1);
    assert(Run(Side::Host, zone, Role::Copy, false, occ) == Decision::DropOccupied && occ == 1);    // came back inside it: no enter, and still no exit
    assert(Run(Side::Host, zone, Role::Local, false, occ) == Decision::PassRelay && occ == 0);
    assert(Run(Side::Off, zone, Role::Local, true, occ) == Decision::Native && occ == 1);           // alone: retail, but counted
    assert(Run(Side::Host, zone, Role::Copy, true, occ) == Decision::DropOccupied && occ == 3);
    assert(Run(Side::Host, zone, Role::Local, false, occ) == Decision::DropOccupied && Run(Side::Off, zone, Role::Copy, false, occ) == Decision::Native && occ == 0);
    // Who looks at something is asked of each player's own camera: the boxes that start the cones are each player's own.
    const tc::Row *flyby = nullptr, *flyby1 = nullptr, *frost = nullptr;
    for (unsigned t = 0; t < tc::TableCount; ++t) {
        if (const auto* r = Find(tc::Tables[t], 0xA1163F54u, 0x5F472BEBu)) flyby = r;
        if (const auto* r = Find(tc::Tables[t], 0x09BE1E70u, 0x5F472BEBu)) flyby1 = r;
        for (unsigned i = 0; i < tc::Tables[t].count; ++i) if (std::strstr(tc::Tables[t].rows[i].name, "M21_Pt01/damage")) frost = &tc::Tables[t].rows[i]; }
    assert(flyby && flyby->cls == tc::Class::P && flyby1 && flyby1->cls == tc::Class::S && frost && frost->cls == tc::Class::P);

    // L, a lift car's In_lift ([net] lift_relay): the host passes the copy natively (its lift counts and
    // carries it, every rider counts, no first-in/last-out); the client keeps P. Off: exactly P.
    unsigned liftBoxes = 0;
    for (unsigned i = 0; i < tc::Count; ++i) liftBoxes += tc::Rows[i].cls == tc::Class::L;
    assert(liftBoxes == 6);   // two Large_Lift pairs, one Internal_Lift pair
    const auto* car = Find(0xF86B5D20u, 0x779B8BEEu);   // Security lift, Bottom_Floor/In_lift
    assert(car && car->cls == tc::Class::L && car->kind == tc::Kind::Box && car->paired && std::strstr(car->name, "In_lift"));
    auto RunLift = [&](Side side, Role role, bool enter, bool lift) {
        Input in; in.side = side; in.row = car; in.role = role; in.enter = enter; in.lift = lift; occ = 0;
        const auto d = Decide(in, occ); assert(occ == 0); return d;
    };
    assert(RunLift(Side::Host, Role::Copy, true, true) == Decision::PassRider);
    assert(RunLift(Side::Host, Role::Copy, false, true) == Decision::PassRider);
    assert(RunLift(Side::Host, Role::Local, true, true) == Decision::Pass);
    assert(RunLift(Side::Host, Role::Npc, true, true) == Decision::Pass);
    assert(RunLift(Side::Client, Role::Copy, true, true) == Decision::DropCopyPresentation);
    assert(RunLift(Side::Client, Role::Local, true, true) == Decision::Pass);
    assert(RunLift(Side::Host, Role::Copy, true, false) == Decision::DropCopyPresentation);   // off: P
    assert(RunLift(Side::Client, Role::Local, false, false) == Decision::Pass);
    assert(RunLift(Side::Off, Role::Copy, true, true) == Decision::Native);
    assert(!std::strcmp(ClassName(tc::Class::L), "L"));
    // The car's call/panel boxes stay presentation.
    const auto* panel = Find(0x05B02FCAu, 0xE0C21D86u);
    assert(panel && panel->cls == tc::Class::P);

    // Replay subjects: S from the host's player = the host's copy; everything else the client's own player.
    assert(ReplaySubject(tc::Class::S, 0) == Subject::HostCopy);
    assert(ReplaySubject(tc::Class::S, 1) == Subject::Own);
    assert(ReplaySubject(tc::Class::SP, 0) == Subject::Own);

    // The copy without a script pair of its own: the own player stands in for story and host-only boxes that pass, nothing else.
    assert(StandsIn(tc::Class::S, Role::Copy, Decision::PassRelay, 0xA1A00007u) && StandsIn(tc::Class::H, Role::Copy, Decision::Pass, 0xA1A00007u));
    assert(!StandsIn(tc::Class::S, Role::Copy, Decision::PassRelay, 0x5EA80A72u) && !StandsIn(tc::Class::S, Role::Local, Decision::PassRelay, 0xA1A00007u));
    assert(!StandsIn(tc::Class::S, Role::Copy, Decision::DropOccupied, 0xA1A00007u) && !StandsIn(tc::Class::P, Role::Copy, Decision::DropCopyPresentation, 0xA1A00007u));
    assert(!StandsIn(tc::Class::L, Role::Copy, Decision::PassRider, 0xA1A00007u) && !StandsIn(tc::Class::Native, Role::Copy, Decision::Native, 0xA1A00007u));

    for (unsigned d = 0; d < unsigned(Decision::Count); ++d) assert(std::strcmp(DecisionName(Decision(d)), "?"));

    // Per-level tables (generate.py, one per session level; the runtime passes the active level's): every row
    // resolves in its own table, a TECH_COMMS volume is not in another level's, and the hand-reviewed gates
    // (SE, SS) exist only in TECH_COMMS; the rest follow volumes.py. Another level's L rows are its lift cars (lift_catalog.h).
    assert(tc::TableCount >= 2 && tc::Tables[0].rows == tc::Rows && tc::Tables[0].count == tc::Count);
    for (unsigned t = 0; t < tc::TableCount; ++t) {
        const auto& table = tc::Tables[t];
        for (unsigned i = 0; i < table.count; ++i) assert(Find(table, table.rows[i].leaf, table.rows[i].parent) == &table.rows[i]);
        if (t) {
            assert(!Find(table, 0xF829C052u, 0x7BA207BCu));   // MotionTracker_Tut is TECH_COMMS's
            for (unsigned i = 0; i < table.count; ++i)
                assert(table.rows[i].cls != tc::Class::SE && table.rows[i].cls != tc::Class::SS);
        }
    }
    // Mission 2 (HAB_AIRPORT): the box that asks whether a player looks at its objective is each player's own (beat_catalog.h has
    // the answer), a fuse box's story is relayed, a jumpscare's NPC box is the host's alone,
    // and the film with Axel begins for whoever walks in: a beat (tools/trigger-manifest/together.py) brings the other one along.
    for (unsigned t = 0; t < tc::TableCount; ++t) if (!std::strcmp(tc::Tables[t].level, "HAB_AIRPORT")) {
        const auto cls = [&](uint32_t leaf) { const auto* r = Find(tc::Tables[t], leaf, 0x5F472BEBu); return r ? r->cls : tc::Class::Native; };
        assert(cls(0xFB26BF1Eu) == tc::Class::P && cls(0x01F6AF51u) == tc::Class::S && cls(0xF39D7FBEu) == tc::Class::H && cls(0x4F953021u) == tc::Class::P);
    }
    const tc::Table none{"", "", nullptr, 0};
    assert(!Find(none, 0xF829C052u, 0x7BA207BCu));
    std::printf("trigger_policy: ok (%u catalog volumes; %u level tables)\n", tc::Count, tc::TableCount);
    return 0;
}
