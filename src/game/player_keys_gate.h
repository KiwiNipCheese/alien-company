#pragma once
#include <atomic>
#include <cstdint>
#include "game/player_keys_policy.h"

// What the input hooks and the two physics ticks ask about the help keys (game/player_keys.h). Header only; every answer is "no" until
// player_keys.cpp publishes something.
namespace aimp::player_keys_gate {
// This process's own body while it flies or is being set down: its buttons are neutral, the look stays.
inline std::atomic<uintptr_t> held{0};
inline bool InputHeld(uintptr_t body){return body&&held.load(std::memory_order_acquire)==body;}
// The partner's last word on its flight (tick|1) and what it was.
inline std::atomic<uint32_t> fliesAt{0};inline std::atomic<bool> flies{false};
inline bool PartnerFlies(uint32_t now){
    const auto at=fliesAt.load(std::memory_order_acquire);
    return at&&int32_t(now-at)<int32_t(flies.load(std::memory_order_acquire)?player_keys::kFliesMs:player_keys::kLandsMs);}
// After every step of the physics phase (player_teleport.cpp Phase).
inline std::atomic<void(*)()> physics{nullptr};
}
