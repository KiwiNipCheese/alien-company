#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

// Retail code identity checks that may run after this mod hooked the site.
//
// A MinHook detour (x86) replaces a function's first bytes with JMP rel32 (E9) straight into the detour, i.e.
// into this DLL. The installer that placed it compared the same retail prologue first, so a later compare of
// that prologue (a lazy check, or a lever that runs in a connected session) meets the detour instead of the
// bytes. Example: full_player_held.cpp hooks 410420 at admission after checking 83 EC 08 53 55 56 8B F1; the
// connected twin dumps hold E9 -> xinput1_3.dll there, so the pause menu Verify() and the twin hack lever,
// which compare the same bytes later, refused (tools/snapshot/native_paths_check.py pause / hack).
namespace aimp::code_signature {

// `actual` (n bytes read at address `at`) holds `expected`, or begins with a JMP rel32 whose target lies in
// [ownBegin, ownEnd): this module's own detour. Anything else (another hook, other code) is a mismatch.
inline bool Matches(const uint8_t* actual, const uint8_t* expected, size_t n, uintptr_t at, uintptr_t ownBegin, uintptr_t ownEnd)
{
    if (!actual || !expected || !n) return false;
    if (!std::memcmp(actual, expected, n)) return true;
    if (n < 5 || actual[0] != 0xE9 || ownBegin >= ownEnd) return false;
    uint32_t rel = 0;
    std::memcpy(&rel, actual + 1, 4);
    const uint32_t target = uint32_t(at) + 5u + rel;   // 32-bit wrap, as the CPU computes it
    return target >= ownBegin && target < ownEnd;
}

// `out` = `bytes` with the 4-byte absolute operand at `offset` set to base + rva: a prologue that names a
// global (e.g. 405FE0's mov eax,[1759B44]) holds the address the loader relocated, never the preferred one.
inline void Relocate(uint8_t* out, const uint8_t* bytes, size_t n, size_t offset, uintptr_t base, uint32_t rva)
{
    std::memcpy(out, bytes, n);
    if (offset + 4 > n) return;
    const uint32_t address = uint32_t(base) + rva;
    std::memcpy(out + offset, &address, 4);
}

}  // namespace aimp::code_signature

#ifdef _WIN32
#include <windows.h>
extern "C" IMAGE_DOS_HEADER __ImageBase;
namespace aimp::code_signature {
// This module's image range: where its detours jump.
inline void OwnImage(uintptr_t& begin, uintptr_t& end)
{
    begin = reinterpret_cast<uintptr_t>(&__ImageBase);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(begin + __ImageBase.e_lfanew);
    end = begin + nt->OptionalHeader.SizeOfImage;
}
// Matches() against this module's range.
inline bool MatchesHere(const uint8_t* actual, const uint8_t* expected, size_t n, uintptr_t at)
{
    uintptr_t begin = 0, end = 0;
    OwnImage(begin, end);
    return Matches(actual, expected, n, at, begin, end);
}
}  // namespace aimp::code_signature
#endif
