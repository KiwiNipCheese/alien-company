#pragma once
#include <cstdint>
namespace aimp {
// Alien4E/4F uses its own selector and player-presentation call sites. These
// hooks never broaden Android ownership or replace native action construction.
bool AlienPairedNativeInstall(uintptr_t base);
bool AlienPairedNativeAvailable();
bool AlienPairedNativeRefresh(uintptr_t selector,uintptr_t victim);
const char* AlienPairedNativeWant(int variant);                  // twin-alien-variant:<n>, on both machines; -1: the engine's own choice
}
