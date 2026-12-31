#include "game/lift_policy.h"
#include "game/trigger_policy.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace aimp::lift_policy;
namespace lw = aimp::lift_wire;

static unsigned ByName(const char* name) {
    for (unsigned i = 0; i < lc::Count; ++i) if (!std::strcmp(lc::Lifts[i].name, name)) return i;
    assert(false); return 0;
}

// Every lift of every session level, both kinds: its pairs resolve back to it, and a ride puts a rider at the same place of the other car.
static void EveryLevel() {
    unsigned small = 0, inLevel = 0, turned = 0;
    for (unsigned t = 0; t < lc::TableCount; ++t) {
        const auto& table = lc::Tables[t]; Use(table); assert(table.count <= lc::Capacity);
        for (unsigned l = 0; l < table.count; ++l) {
            const auto& lift = table.lifts[l]; const bool isSmall = lift.floors[0].box.leaf != 0xF86B5D20u;
            small += isSmall; inLevel += isSmall && !lift.levelLoad; turned += lift.turn != 0.f;
            assert(lift.turn == 0.f || (isSmall && (!std::strcmp(table.level, "HAB_CORPORATEPENT") || !std::strcmp(table.level, "SCI_ANDROIDLAB"))));   // their cars face opposite ways
            for (unsigned f = 0; f < 2 && !lift.levelLoad; ++f) {          // its ride fits the message (SCI_ANDROIDLAB's small lift, 69.9 m, did not)
                lw::Message m; m.kind = lw::Kind::Ride; m.stream = m.sequence = m.id = 1; m.lift = uint8_t(l); m.from = uint8_t(f); m.to = uint8_t(1 - f); m.riders = 3;
                Delta(l, f, m.delta); uint8_t wire[lw::Bytes]; assert(lw::Encode(m, wire, sizeof(wire), table.count) == lw::Bytes);
            }
            for (unsigned f = 0; f < 2; ++f) {
                const auto& fl = lift.floors[f]; const auto& other = lift.floors[1 - f];
                unsigned a = 9, b = 9; Button button = Button::CallBack; PlayerKind kind = PlayerKind::Call;
                assert(FindBox(fl.box.leaf, fl.box.parent, a, b) && a == l && b == f);
                assert(FindIcon(fl.panelIcon.leaf, fl.panelIcon.parent, a, b, button) && a == l && b == f && button == Button::Panel);
                for (unsigned c = 0; c < 2; ++c) {
                    assert(FindIcon(fl.calls[c].icon.leaf, fl.calls[c].icon.parent, a, b, button) && a == l && b == f && button == (c ? Button::CallBack : Button::CallFront));
                    assert(IsLiftLeaf(fl.calls[c].icon.leaf) && IsLiftLeaf(fl.calls[c].players[0].leaf) && IsLiftLeaf(fl.calls[c].players[1].leaf));
                    assert(FindPlayer(fl.calls[c].players[1].leaf, fl.calls[c].players[1].parent, a, b, kind) && a == l && b == f && kind == PlayerKind::Call);
                    assert(!InBox(fl, fl.calls[c].aim, 0.f) && (lift.levelLoad || Distance(fl.calls[c].aim, fl.boxCenter) < kCallReachM)); }   // an exit lift takes no requests
                assert(FindPlayer(fl.panelPlayers[0].leaf, fl.panelPlayers[0].parent, a, b, kind) && a == l && b == f && kind == PlayerKind::Panel);
                assert(PanelFloor(l, fl.boxCenter) == (lift.levelLoad ? -1 : int(f)));
                float to[3], back[3]; Carry(l, f, fl.marker, to); assert(Distance(to, other.marker) < 0.001f);
                const float rider[3] = {fl.boxCenter[0] + 0.4f, fl.boxCenter[1], fl.boxCenter[2] - 0.3f};
                Carry(l, f, rider, to); assert(InBox(other, to, 0.05f));
                Carry(l, 1 - f, to, back); assert(Distance(back, rider) < 0.001f);
                if (lift.turn == 0.f) {float d[3]; Delta(l, f, d); for (unsigned i = 0; i < 3; ++i) assert(std::fabs(rider[i] + d[i] - to[i]) < 0.01f);}   // the plain shift
            }
        }
    }
    assert(small == 20 && inLevel == 3 && turned == 2);
    Use(lc::Tables[0]);
}

// A copy no script finds: the host gives the press animation's outputs, once each and in time.
static void Stands() {
    using namespace aimp::lift_policy;
    Use(lc::Tables[0]);
    const auto& f = T().lifts[0].floors[1]; Output out{};
    Stand s{true, 0, 1, Button::Panel, 1000, 0};
    assert(!StandDue(s, 1299, out) && StandDue(s, 1300, out) && out.key == kStartApplied && out.entity.leaf == 0x641B4253u && out.entity.parent == f.panelIcon.parent);
    assert(s.active && !StandDue(s, 2799, out) && StandDue(s, 2800, out) && out.key == kFinished && !s.active && !StandDue(s, 9000, out));
    s = {true, 0, 0, Button::Panel, 0xFFFFFF00u, 0};
    assert(!StandDue(s, 0x10, out) && StandDue(s, 0x40, out) && out.entity.leaf == 0xA7DC79E7u);
    s = {true, 0, 1, Button::CallBack, 0, 0};
    assert(StandDue(s, 300, out) && out.key == kStartApplied && out.entity.leaf == kCallPress && out.entity.parent == f.calls[1].players[0].parent && !s.active);
    s = {true, 200, 0, Button::Panel, 0, 0}; assert(!StandDue(s, 5000, out) && !s.active);
    assert(!PanelEnterDue(false, false, 499) && PanelEnterDue(false, false, 500) && !PanelEnterDue(true, false, 900) && !PanelEnterDue(false, true, 900));
    assert(RideDone(0, 0).entity.leaf == 0x877952ABu && RideDone(0, 1).entity.leaf == 0x1A7B01DFu && RideDone(0, 1).entity.parent == f.panelIcon.parent);
}

// A floor whose zone the partner keeps loaded: the host reports for it, once per ride, and only for the zone of this world.
static void ZoneReports() {
    unsigned inner = 0;
    for (unsigned t = 0; t < lc::TableCount; ++t) {
        Use(lc::Tables[t]);
        for (unsigned l = 0; l < T().count; ++l) for (unsigned f = 0; f < 2; ++f) {
            const auto& lift = T().lifts[l]; const auto& floor = lift.floors[f]; unsigned a = 9, b = 9;
            assert(floor.wait.leaf && floor.wait.parent == lift.parent && floor.live.leaf && floor.live.parent == lift.parent);
            assert(FindLive(floor.live.leaf, floor.live.parent, a, b) && a == l && b == f && Watched(floor.live.leaf, kDelayDone) && !Watched(floor.live.leaf, kZoneLoaded));
            if (lift.levelLoad) continue;
            ++inner; assert(floor.zone.leaf && Watched(floor.zone.leaf, kZoneLoaded) && Watched(floor.zone.leaf, kZoneUnloaded) && !Watched(floor.zone.leaf, kDelayDone) && FindZone(floor.zone.leaf, floor.zone.parent, a, b) && a == l && b == f);
            assert(!Same(floor.zone, lift.floors[1 - f].zone.leaf, lift.floors[1 - f].zone.parent) && floor.wait.leaf != lift.floors[1 - f].wait.leaf);
        }
    }
    Use(lc::Tables[0]); assert(inner == 14); unsigned a, b; assert(!FindZone(0, 0, a, b) && !Watched(0, kZoneLoaded) && !Watched(0, kDelayDone));
    Arrive ride{true, 1, 1000};
    assert(!ZoneLook(ride, 1000 + kZoneReportMs - 1) && ZoneLook(ride, 1000 + kZoneReportMs) && !ZoneLook(ride, 9000));
    assert(ZoneOwed({0x10, true}, 0x10) && !ZoneOwed({0x10, false}, 0x10) && !ZoneOwed({0x10, true}, 0x20) && !ZoneOwed({0, true}, 0) && !ZoneOwed({}, 0x10));
}

int main() {
    ZoneReports();
    EveryLevel(); Stands();
    // The generated catalog: the two TECH_COMMS Lift_logic_Large instances and the small exit lift.
    assert(lc::Count == 3);
    const unsigned security = ByName("Security_Checkpoint_Section_1/Lift_logic_Large_1");
    const unsigned reception = ByName("Reception_Section_1/Lift_logic_Large_1");
    const auto& sec = lc::Lifts[security];
    assert(!sec.levelLoad && lc::Lifts[reception].levelLoad);
    // twin_scenarios.py LIFT_BOTTOM/LIFT_TOP: 13.3 m up, 1.7 m toward -Z (the top car is the alias override).
    assert(std::fabs(sec.delta[1] - 12.998f) < 0.01f && std::fabs(sec.delta[2] + 1.709f) < 0.01f);
    // Every car's In_lift is a trigger catalog row of class L; pairs resolve back.
    for (unsigned l = 0; l < lc::Count; ++l) for (unsigned f = 0; f < 2; ++f) {
        const auto& fl = lc::Lifts[l].floors[f];
        const auto* row = aimp::trigger_policy::Find(fl.box.leaf, fl.box.parent);
        assert(row && row->cls == aimp::trigger_catalog::Class::L);
        unsigned lift = 9, floor = 9; Button b = Button::CallBack; PlayerKind k = PlayerKind::Call;
        assert(FindBox(fl.box.leaf, fl.box.parent, lift, floor) && lift == l && floor == f);
        assert(FindIcon(fl.panelIcon.leaf, fl.panelIcon.parent, lift, floor, b) && lift == l && floor == f && b == Button::Panel);
        assert(FindIcon(fl.calls[1].icon.leaf, fl.calls[1].icon.parent, lift, floor, b) && b == Button::CallBack);
        assert(FindIcon(fl.calls[0].icon.leaf, fl.calls[0].icon.parent, lift, floor, b) && b == Button::CallFront);
        assert(FindPlayer(fl.panelPlayers[1].leaf, fl.panelPlayers[1].parent, lift, floor, k) && k == PlayerKind::Panel && lift == l && floor == f);
        assert(FindPlayer(fl.calls[1].players[0].leaf, fl.calls[1].players[0].parent, lift, floor, k) && k == PlayerKind::Call);
        assert(IsLiftLeaf(fl.panelIcon.leaf) && IsLiftLeaf(fl.panelPlayers[0].leaf) && IsLiftLeaf(fl.calls[0].players[1].leaf));
        // The panel and its rider marker sit inside the car; the call buttons outside it.
        assert(InBox(fl, fl.marker, 0.f));
        assert(!InBox(fl, fl.calls[0].aim, 0.f) && Distance(fl.calls[0].aim, fl.boxCenter) < kCallReachM);
        // The panel's PlayerTriggerBox_1 (the client enables it) shares the panel icon's LiftNumbers instance.
        const auto* box = aimp::trigger_policy::Find(kPanelBoxLeaf, fl.panelIcon.parent);
        assert(box && box->kind == aimp::trigger_catalog::Kind::PTB && std::strstr(box->name, "LiftNumbers_1/PlayerTriggerBox_1"));
        assert(PanelFloor(l, fl.marker) == (lc::Lifts[l].levelLoad ? -1 : int(f)));
    }
    unsigned lift = 0, floor = 0;
    assert(!FindBox(0xF86B5D20u, 0x12345678u, lift, floor) && !IsLiftLeaf(0x12345678u));

    // Geometry: the twin points (twin_scenarios.py LIFT_BOTTOM / LIFT_TOP / LIFT_CALL).
    const float bottomHost[3] = {-6.65f, 12.73f, 13.88f}, bottomClient[3] = {-4.85f, 12.73f, 13.88f};
    const float topClient[3] = {-4.83f, 25.73f, 12.17f}, call[3] = {-5.80f, 12.75f, 10.40f};
    assert(InBox(sec.floors[0], bottomHost, 0.f) && InBox(sec.floors[0], bottomClient, 0.f));
    assert(InBox(sec.floors[1], topClient, 0.f) && !InBox(sec.floors[0], call, kCarMarginM));
    float d[3]; Delta(security, 0, d);
    const float landed[3] = {bottomClient[0] + d[0], bottomClient[1] + d[1], bottomClient[2] + d[2]};
    assert(InBox(sec.floors[1], landed, 0.f));
    Delta(security, 1, d); assert(d[1] < -12.f);

    // Client: what a host ride does for its own player.
    assert(Ride(security, 0, bottomClient) == RideAction::Teleport);
    assert(Ride(security, 0, topClient) == RideAction::AlreadyThere);
    assert(Ride(security, 0, call) == RideAction::NotInCar);
    assert(Ride(security, 0, bottomClient, false) == RideAction::Teleport);     // inside, though the host missed it
    {   // Half a metre outside the box: only for one the host names a rider (its copy is late).
        const auto& car = T().lifts[security].floors[0]; float p[3]{bottomClient[0], bottomClient[1], bottomClient[2]}; unsigned step = 0;
        while (InBox(car, p, 0.5f) && step++ < 400) p[0] += 0.02f;
        assert(step < 400 && InBox(car, p, kCarMarginM) && !InBox(car, p, kNotRiderMarginM));
        assert(Ride(security, 0, p) == RideAction::Teleport && Ride(security, 0, p, false) == RideAction::NotInCar);
    }
    assert(Ride(security, 1, topClient) == RideAction::Teleport);
    // Client: the panel box to enable is the car its own player stands in (never a level-load lift's).
    assert(PanelFloor(security, bottomClient) == 0 && PanelFloor(security, bottomHost) == 0);
    assert(PanelFloor(security, topClient) == 1);
    assert(PanelFloor(security, call) == -1);
    assert(PanelFloor(reception, bottomClient) == -1 && PanelFloor(7, bottomClient) == -1);
    {   // The friend's early panel press waits until the ride's destination panel goes live, bounded.
        LiftState s;
        assert(PanelHold(Button::Panel, s, 0) == Hold::Press);                  // no ride yet
        Rode(s, 0, 1000);assert(s.arriveFloor == 1 && !s.arrived && s.rideAt == 1000);
        assert(PanelHold(Button::Panel, s, 0) == Hold::Wait && PanelHold(Button::Panel, s, kPanelReadyWaitMs - 1) == Hold::Wait);
        assert(PanelHold(Button::Panel, s, kPanelReadyWaitMs) == Hold::Expired && PanelHold(Button::CallBack, s, 0) == Hold::Press);
        PanelEntered(s, 0);assert(!s.arrived);                                   // the car it left
        PanelEntered(s, 1);assert(s.arrived && PanelHold(Button::Panel, s, 0) == Hold::Press);
        Rode(s, 1, 9000);assert(s.arriveFloor == 0 && PanelHold(Button::Panel, s, 0) == Hold::Wait);
    }

    // Host: a friend's request.
    LiftState s;
    RequestIn in; in.lift = security; in.floor = 0; in.button = Button::Panel; in.copyRoot = bottomClient; in.now = 100000;
    assert(Admit(in, s) == lw::Verdict::Applied);
    in.relay = false; assert(Admit(in, s) == lw::Verdict::Disabled); in.relay = true;
    in.copyRoot = nullptr; assert(Admit(in, s) == lw::Verdict::NoCopy); in.copyRoot = call;
    assert(Admit(in, s) == lw::Verdict::NotInCar);                     // the panel is in the car
    Occupy(s, 0, true, true); assert(Admit(in, s) == lw::Verdict::Applied);   // the L events say it is
    Occupy(s, 0, true, false);
    in.button = Button::CallFront; assert(Admit(in, s) == lw::Verdict::Applied);
    const float far[3] = {-5.8f, 12.75f, 2.0f};
    in.copyRoot = far; assert(Admit(in, s) == lw::Verdict::OutOfReach); in.copyRoot = call;
    in.lift = reception; assert(Admit(in, s) == lw::Verdict::LevelLoad); in.lift = security;
    in.lift = 7; assert(Admit(in, s) == lw::Verdict::Unresolved); in.lift = security;
    s.owner = Owner::Host; s.pressAt = in.now - 1000; assert(Admit(in, s) == lw::Verdict::Busy);
    s.pressAt = in.now - kPressBusyMs; assert(Admit(in, s) == lw::Verdict::Applied);
    s.rode = true; s.rideAt = in.now - 2000; assert(Admit(in, s) == lw::Verdict::Busy);
    s.rideAt = in.now - kRideBusyMs; assert(Admit(in, s) == lw::Verdict::Applied);

    // Host: lift VariableThePlayer reads.
    LiftState t; PlayerIn p; p.copyBound = true; p.now = 200000;
    // The copy's press binding (within the press window): the copy presses.
    t.owner = Owner::Copy; t.pressAt = p.now - 100; t.pressFloor = 0; t.pressButton = Button::Panel;
    p.kind = PlayerKind::Panel; auto o = Player(p, t); assert(o.answer == Answer::Copy && !o.ride);
    p.kind = PlayerKind::Call; o = Player(p, t); assert(o.answer == Answer::Copy && !o.ride);
    p.copyBound = false; o = Player(p, t); assert(o.answer == Answer::Retail); p.copyBound = true;
    // The host's own press binding: retail.
    t.owner = Owner::Host; p.kind = PlayerKind::Panel; o = Player(p, t); assert(o.answer == Answer::Retail && !o.ride);
    // The ride binding: the host in the departing car -> retail (the host rides), riders as seen.
    t.pressAt = p.now - 3000; t.occupancy[0] = 3; o = Player(p, t);
    assert(o.ride && o.answer == Answer::Retail && o.riders == (lw::RiderHost | lw::RiderClient));
    // The host not in the car, the copy pressed its panel: the copy rides (on the host) and is a rider.
    t.owner = Owner::Copy; t.occupancy[0] = 0; o = Player(p, t);
    assert(o.ride && o.answer == Answer::Copy && o.riders == lw::RiderClient);
    // Nobody pressed that car's panel and nobody is in it: retail, an empty ride is still relayed.
    t.owner = Owner::Host; o = Player(p, t); assert(o.ride && o.answer == Answer::Retail && !o.riders);
    // One ride per latch; a call VariableThePlayer outside a press is never a ride.
    t.rode = true; t.rideAt = p.now - 1000; o = Player(p, t); assert(!o.ride);
    t.rideAt = p.now - kRideLatchMs; o = Player(p, t); assert(o.ride);
    p.kind = PlayerKind::Call; o = Player(p, t); assert(!o.ride && o.answer == Answer::Retail);
    p.relay = false; p.kind = PlayerKind::Panel; t.owner = Owner::Copy; t.pressAt = p.now - 10; o = Player(p, t);
    assert(o.answer == Answer::Retail && !o.ride);

    // Occupancy bits.
    LiftState u; Occupy(u, 1, false, true); Occupy(u, 1, true, true); assert(u.occupancy[1] == 3);
    Occupy(u, 1, false, false); assert(u.occupancy[1] == 2); Occupy(u, 5, true, true); assert(u.occupancy[0] == 0);
    std::printf("lift_policy: ok (%u lifts)\n", lc::Count);
    return 0;
}
