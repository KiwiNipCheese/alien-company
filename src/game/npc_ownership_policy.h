#pragma once
#include <cstdint>

// Pure decisions of passive NPC replicas (npc_ownership.cpp).
//
// Every Character has a per-character "locally owned" byte at spec+1F
// (Character+64 -> manager record+30). For NPCs the factory sets it from
// IsHost(), so it is always 1 without a transport. Held at 0, the engine's own
// authority checks treat the body as owned elsewhere: the AI component update
// (3342A0) stops scheduling its behaviour-tree executor (334495) and the damage
// entries (3CC900, 3D0C10, 3D0C70, 3CAAC0) refuse local hits, for every species.
//
// Lifetime rule: an object must see one flag
// value for its whole life. No NPC-reachable constructor or destructor walks
// local-only sub-objects (the one that crashed, 24D140, also requires spec+1C),
// so the byte is flipped once, in the body's own AI phase before the executor
// is scheduled there (so no behaviour-tree frame ever runs on a replica), and
// restored only in that same body's phase once this process is no longer a
// client. A body whose identity changed is forgotten without a write. The
// factory's creation bit body+307 is never touched: the activity manager
// update (3C2450) and the pre-update (3D3DB0) keep running for the replica's
// host-driven movement, facing and paired requests.
namespace aimp::npc_ownership {

enum class Action : uint8_t { None, Hold, Reassert, Restore, Forget };

struct Observation {
    bool enabled = false;    // [net] npc_passive_replicas and this process is an NPC replica client
    // Host only: the timed [spawn] alien gate holds this body (its script pair) passive until the
    // client's replica of it is bound (npc_position_channel.cpp PositionHostAlienSpawn).
    bool hostHold = false;
    bool bodyValid = false;  // Character vtable, readable spec
    bool npc = false;        // generic NPC kind (npc_kind.h) and spec+1C == 0
    bool held = false;       // this module holds the body's byte
    bool heldSame = false;   // the held record matches the live body (id, spec, generation)
    uint8_t flag = 1;        // live spec+1F
};

constexpr Action Decide(const Observation& o)
{
    const bool want = o.npc && (o.enabled || o.hostHold);
    if (o.held) {
        if (!o.bodyValid || !o.heldSame) return Action::Forget;           // another lifetime: no write
        if (!want) return o.flag ? Action::Forget : Action::Restore;      // released: restore in its own phase
        return o.flag ? Action::Reassert : Action::None;                   // someone wrote it back
    }
    return want && o.bodyValid && o.flag == 1 ? Action::Hold : Action::None;
}

// The record at this address was another lifetime's: the engine has given its memory to a new character. The body that lives there now is
// decided on at once, in the same phase. Until 0.10.20 it was held one phase later, so its behaviour tree ran once, and what that one frame
// asked for nobody ended.
constexpr Action AfterForget(Observation o) { o.held = o.heldSame = false; return Decide(o); }

// What 3342A0 does next for this body: the executor at component+F8 is
// scheduled only when spec+1F is set (334495). Mirrors the native test.
constexpr bool ExecutorScheduled(bool executorPresent, uint8_t flag) { return executorPresent && flag != 0; }

constexpr const char* ActionName(Action a)
{
    return a == Action::Hold ? "hold" : a == Action::Reassert ? "reassert" : a == Action::Restore ? "restore" :
           a == Action::Forget ? "forget" : "none";
}

} // namespace aimp::npc_ownership
