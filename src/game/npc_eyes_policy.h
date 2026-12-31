#pragma once
#include "game/door_binding.h"
#include <cstdint>

// The eyes of the Working Joes on the friend's machine: white calm, red aggressive, dark dead. They tell a player whether a Joe is dangerous.
//
// Retail (level data, the same in all 17 levels): each Joe composite holds Android_Eyes_Shared. Its NPC_Aggression_Monitor (AC827490) fires on_aggressive when
// the Joe's alertness ([Character+34CC]+8) becomes 2; that triggers the LogicGate is_a_corpse_trap (EE88F36C), and unless the Joe is one that lies on the floor
// (is_corpse_trap_on_start) its on_disallowed sets the colour (Android_Eyes_1.Col_red). Nothing ever turns them back but a script (eyes_on, M11 and M21);
// `killed` turns them dark. A replica has no brain, so nobody raises its alertness: a Joe that strangled the friend looked at them with white eyes (0 of 16
// hostile Joes in the runs; only a story script or a loaded save raised it on both).
//
// So the client triggers that very gate of a replica whose host is aggressive (NTS1 carries the alertness, npc_tension_wire.h). The look only: the replica's
// alertness, target, voice and movement stay as they are. [ownership] npc_eyes (1).
namespace aimp::npc_eyes {
constexpr uint32_t kCharacter = 0xB360341C, kGate = 0xEE88F36C, kTrigger = 0xD9D0CA29;
constexpr uint8_t kAggressive = 2, kUnknown = 0xFF;
struct Kind {uint32_t logic, eyes;};
constexpr Kind kKinds[] = {{0x1571CE30, 0xF83B9F33}, {0x4EE45009, 0x61D5B90A}};     // Android_NPC, Android_Heavy_NPC: NPC_Logic_2, Android_Eyes_Shared_1

// The script pair's parent of the gate in the eyes of the Joe whose Character has this path (..., Joe, NPC_Logic, Character); 0: no such Joe.
inline uint32_t GateParent(const entity_path::Path& character) {
    if (character.count < 4 || character.count > character.Capacity || character.ids[character.count - 1] != kCharacter) return 0;
    for (const auto& k : kKinds) if (character.ids[character.count - 2] == k.logic) {
        auto gate = character; gate.ids[gate.count - 2] = k.eyes; gate.ids[gate.count - 1] = kGate;
        return door_binding::ParentHash(gate);
    }
    return 0;
}

// One replica's life.
struct Eyes {
    static constexpr uint32_t kSettleMs = 500, kAgainMs = 1000;     // a Joe just made gets its eyes a few frames after its body
    static constexpr uint8_t kTries = 10;
    uint32_t since = 0, next = 0; uint8_t tries = 0; bool seen = false, red = false;
    // own: the replica's own alertness; at 2 the game has done it by itself. True: trigger the gate now, and say with Turned() whether it went.
    bool Due(uint8_t host, uint8_t own, bool alive, uint32_t now) {
        if (!alive) return false;
        if (!seen) {seen = true; since = now;}
        if (own == kAggressive) red = true;
        if (red || host != kAggressive || uint32_t(now - since) < kSettleMs || tries >= kTries || (tries && int32_t(now - next) < 0)) return false;
        ++tries; next = now + kAgainMs; return true;
    }
    void Turned(bool ok) {if (ok) red = true;}
};
}
