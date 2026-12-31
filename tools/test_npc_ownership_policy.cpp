#include "game/npc_ownership_policy.h"
#include "game/npc_kind.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>
using namespace aimp::npc_ownership;
namespace kind = aimp::npc_kind;

// A replica NPC on a client with passive replicas on, byte still native (1).
static Observation Replica()
{
    Observation o;
    o.enabled = true; o.bodyValid = true; o.npc = true; o.flag = 1;
    return o;
}

int main()
{
    // Hold every replica NPC from its first AI phase, once. No gate record is
    // needed: the hold itself is what keeps the first behaviour-tree frame away.
    auto o = Replica();
    assert(Decide(o) == Action::Hold);
    o.enabled = false; assert(Decide(o) == Action::None);             // switch off / host / single player
    o = Replica(); o.npc = false; assert(Decide(o) == Action::None);  // never a player, never the Alien
    o = Replica(); o.bodyValid = false; assert(Decide(o) == Action::None);
    o = Replica(); o.flag = 0; assert(Decide(o) == Action::None);     // already not local: not ours to own

    // Steady state and a byte written back by somebody else.
    o = Replica(); o.held = true; o.heldSame = true; o.flag = 0;
    assert(Decide(o) == Action::None);
    o.flag = 1; assert(Decide(o) == Action::Reassert);

    // Release: restore in the body's own phase only while it is the same lifetime.
    o = Replica(); o.held = true; o.heldSame = true; o.flag = 0;
    o.enabled = false; assert(Decide(o) == Action::Restore);          // session ended / switch turned off
    o.flag = 1; assert(Decide(o) == Action::Forget);                  // already 1: nothing to write
    o = Replica(); o.held = true; o.heldSame = true; o.flag = 0; o.npc = false;
    assert(Decide(o) == Action::Restore);                              // no longer an NPC kind we hold
    o = Replica(); o.held = true; o.heldSame = false; o.flag = 0;
    assert(Decide(o) == Action::Forget);                              // another lifetime at that address
    o = Replica(); o.held = true; o.heldSame = true; o.bodyValid = false; o.flag = 0;
    assert(Decide(o) == Action::Forget);                              // never write into an unknown object

    // ...and the new character in that memory is decided on at once: no phase in between runs its behaviour tree.
    assert(AfterForget(o) == Action::None);                            // (what is there cannot be read as a character: still no write)
    o = Replica(); o.held = true; o.heldSame = false;                  // its own spec+1F is 1, as the factory sets it
    assert(Decide(o) == Action::Forget && AfterForget(o) == Action::Hold);
    o.npc = false; assert(AfterForget(o) == Action::None);
    o = Replica(); o.held = o.heldSame = true; o.enabled = false;
    assert(Decide(o) == Action::Forget && AfterForget(o) == Action::None);   // a plain release stays one

    // Host: the timed Alien's spawn gate holds that one body like a replica until the
    // client's replica of it is bound, then restores it in the body's own phase.
    {
        Observation gate; gate.hostHold = true; gate.bodyValid = true; gate.npc = true; gate.flag = 1;
        assert(Decide(gate) == Action::Hold);                          // first AI phase: before any tree frame
        gate.held = true; gate.heldSame = true; gate.flag = 0;
        assert(Decide(gate) == Action::None);                          // held until released
        gate.flag = 1; assert(Decide(gate) == Action::Reassert);
        gate.flag = 0; gate.hostHold = false; assert(Decide(gate) == Action::Restore);   // released
        gate.flag = 1; assert(Decide(gate) == Action::Forget);
        Observation player; player.hostHold = true; player.bodyValid = true; player.npc = false; player.flag = 1;
        assert(Decide(player) == Action::None);                        // a player body is never held
    }

    // Mirror of 3342A0/334495: the executor runs only for a set byte.
    assert(ExecutorScheduled(true, 1) && !ExecutorScheduled(true, 0) && !ExecutorScheduled(false, 1));
    assert(ActionName(Action::Restore)[0] == 'r');

    // Which species a client holds passive (npc_kind.h): every generic NPC kind,
    // the Alien included, never a player body.
    assert(!kind::Generic(kind::Player) && kind::Generic(kind::Alien) && kind::Generic(kind::Android));
    // Drive envelope: walkers 3 m/s and an 8 m / 0.75 m correction; the Alien
    // runs up to 12 m/s and follows any relocation (vents, backstage) by reset.
    assert(kind::DriveOf(kind::Android).maxSpeed == 3.0f && kind::DriveOf(3).followCorrection == 8.0f &&
           kind::DriveOf(kind::Android).verticalCorrection == .75f && kind::DriveOf(kind::Android).correctionCooldownMs == 1000);
    assert(kind::DriveOf(kind::Alien).maxSpeed == 12.0f && kind::DriveOf(kind::Alien).maxSampleSpeed == 12.0f &&
           kind::DriveOf(kind::Alien).followCorrection > 1000.0f && kind::DriveOf(kind::Alien).verticalCorrection > 1000.0f);
    // [net] npc_run_speed: people and Joes keep up with a runner, the Alien is not touched, 3 is the old envelope.
    kind::runSpeed = 8.0f;
    for (uint32_t k : {2u, 3u, 4u, 6u, 7u, 9u})
        assert(kind::DriveOf(k).maxSpeed == 8.0f && kind::DriveOf(k).maxSampleSpeed == 8.0f && kind::DriveOf(k).correctionCooldownMs == 500 &&
               kind::DriveOf(k).followCorrection == 8.0f && kind::DriveOf(k).verticalCorrection == .75f);
    assert(kind::DriveOf(kind::Alien).maxSpeed == 12.0f && kind::DriveOf(kind::Alien).maxSampleSpeed == 12.0f && kind::DriveOf(kind::Alien).correctionCooldownMs == 500);
    kind::runSpeed = 3.0f;
    assert(kind::DriveOf(3).maxSampleSpeed == 4.0f && kind::DriveOf(3).correctionCooldownMs == 1000);
    {   // A client holds the Alien like any other generic NPC.
        Observation alien; alien.enabled = true; alien.bodyValid = true; alien.npc = kind::Generic(kind::Alien); alien.flag = 1;
        assert(Decide(alien) == Action::Hold);
    }
    for (uint32_t k = 3; k <= kind::MaxKind; ++k) assert(kind::Generic(k));
    assert(!kind::Generic(kind::MaxKind + 1) && !kind::Generic(0xFFFFFFFFu));
    // Paired grabs and their eligibility waiver: the Android and (since) the Alien; humans have none. Only the sprinting Alien aligns
    // its replica onto the host's sample before a replicated begin.
    assert(kind::For(kind::Android).pairedAttacker && kind::For(kind::Android).waiveEligibility);
    assert(kind::For(kind::Alien).pairedAttacker && kind::For(kind::Alien).waiveEligibility);
    assert(kind::For(kind::HeavyAndroid).pairedAttacker && kind::For(kind::HeavyAndroid).waiveEligibility);
    assert(!kind::For(3).pairedAttacker);
    assert(kind::DriveOf(kind::Alien).alignPairedBegin && !kind::DriveOf(kind::Android).alignPairedBegin);
    // Pose template on the wire: the kind itself (Joes keep the historic 2).
    assert(kind::PoseTemplate(kind::Android) == 2 && kind::PoseTemplate(3) == 3 && kind::ValidPoseTemplate(1));
    assert(!kind::ValidPoseTemplate(0) && !kind::ValidPoseTemplate(kind::MaxKind + 1));
    std::puts("npc_ownership_policy: passive replica decisions and species table ok");
    return 0;
}
