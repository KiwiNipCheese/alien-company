// core/code_signature.h: retail prologue checks that meet this mod's own MinHook detour, and relocated operands.
#include "core/code_signature.h"
#include <cassert>
#include <cstdio>

using namespace aimp::code_signature;

int main()
{
    const uint8_t find[] = {0x83, 0xEC, 0x08, 0x53, 0x55, 0x56, 0x8B, 0xF1};
    // The connected host twin dump : AI.exe at 00DC0000, 410420 (VA 011D0420)
    // holds E9 CB C7 67 6A -> 6B84CBF0, inside xinput1_3.dll (6B810000).
    const uintptr_t at = 0x011D0420, mod = 0x6B810000, modEnd = 0x6B810000 + 0x400000;
    const uint8_t detoured[] = {0xE9, 0xCB, 0xC7, 0x67, 0x6A, 0x56, 0x8B, 0xF1};
    assert(Matches(find, find, sizeof(find), at, mod, modEnd));                      // pristine
    assert(Matches(detoured, find, sizeof(find), at, mod, modEnd));                  // our own detour
    assert(!Matches(detoured, find, sizeof(find), at, 0x10000000, 0x10100000));      // a detour into another module
    assert(!Matches(detoured, find, sizeof(find), at, mod, mod));                    // no own range known
    uint8_t other[sizeof(find)];
    for (unsigned i = 0; i < sizeof(find); ++i) other[i] = find[i];
    other[7] = 0xF2;
    assert(!Matches(other, find, sizeof(find), at, mod, modEnd));                    // different code
    assert(!Matches(detoured, find, 4, at, mod, modEnd));                            // too short to be a JMP rel32
    assert(!Matches(nullptr, find, sizeof(find), at, mod, modEnd) && !Matches(find, find, 0, at, mod, modEnd));
    // Backward jump with a 32-bit wrap: target = at + 5 + rel (mod 2^32).
    const uint8_t back[] = {0xE9, 0xFB, 0xFF, 0xFF, 0xFF, 0, 0, 0};                  // rel -5: jumps to itself
    assert(Matches(back, find, sizeof(find), at, at, at + 1));

    // 405FE0: mov eax,[1759B44] at the preferred base 00400000; relocated with the image.
    const uint8_t close[] = {0xA1, 0, 0, 0, 0, 0x83, 0xB8, 0x6C};
    uint8_t expected[8];
    Relocate(expected, close, sizeof(close), 1, 0x00400000, 0x1359B44);
    const uint8_t preferred[] = {0xA1, 0x44, 0x9B, 0x75, 0x01, 0x83, 0xB8, 0x6C};
    assert(Matches(preferred, expected, 8, 0, 0, 0));
    Relocate(expected, close, sizeof(close), 1, 0x00DC0000, 0x1359B44);               // the twin dump's base
    const uint8_t dumped[] = {0xA1, 0x44, 0x9B, 0x11, 0x02, 0x83, 0xB8, 0x6C};        // as dumped at 00DC0000+405FE0
    assert(Matches(dumped, expected, 8, 0, 0, 0) && !Matches(preferred, expected, 8, 0, 0, 0));
    Relocate(expected, close, sizeof(close), 6, 0x00DC0000, 0x1359B44);               // operand past the end: copy only
    assert(Matches(close, expected, 8, 0, 0, 0));
    std::puts("code_signature: ok");
    return 0;
}
