#include "game/clone_binding.h"
#include <cstdio>
int main() {
    aimp::CloneBinding b{15, {0xB222F72F, 0xA1A0000F}, 0x20000000};
    const uint32_t key[] = {0xB222F72F, 0xA1A0000F};
    const uint32_t otherComposite[] = {0xB222F730, 0xA1A0000F};
    const uint32_t player[] = {0xB222F72F, 0x84F4DFF8};
    if (!b.CanResolve(0, key, 0x12345678, 0x12345678, 15)) return 1;
    if (b.CanResolve(1, key, 0x12345678, 0x12345678, 15)) return 2;
    if (b.CanResolve(0, otherComposite, 0x12345678, 0x12345678, 15)) return 3;
    if (b.CanResolve(0, player, 0x12345678, 0x12345678, 15)) return 4;
    if (b.CanResolve(0, key, 0x12345677, 0x12345678, 15)) return 5;
    if (b.CanResolve(0, key, 0x12345678, 0x12345678, 16)) return 6;
    if (!b.CanResolvePairedCharacter(0,key,0x12345678,0x12345678,15,0x65FB9D,0x65FB9D,0x4A4610,0x4A4610)) return 9;
    if (b.CanResolvePairedCharacter(0,key,0x12345678,0x12345678,15,0x65FB9E,0x65FB9D,0x4A4610,0x4A4610)) return 10;
    if (b.CanResolvePairedCharacter(0,key,0x12345678,0x12345678,15,0x65FB9D,0x65FB9D,0x4A4620,0x4A4610)) return 11;
    if (b.CanResolvePairedCharacter(1,key,0x12345678,0x12345678,15,0x65FB9D,0x65FB9D,0x4A4610,0x4A4610)) return 12;
    if (b.CanResolvePairedCharacter(0,player,0x12345678,0x12345678,15,0x65FB9D,0x65FB9D,0x4A4610,0x4A4610)) return 13;
    if (b.CanResolvePairedCharacter(0,key,0x12345678,0x12345678,16,0x65FB9D,0x65FB9D,0x4A4610,0x4A4610)) return 14;
    b.body = 0;
    if (b.CanResolve(0, key, 0x12345678, 0x12345678, 15)) return 7;
    b = {};
    if (b.CanResolve(0, key, 0x12345678, 0x12345678, 15)) return 8;
    puts("PASS: fallback requires exact pair, live identity and null native result; player/other keys preserved");
}
