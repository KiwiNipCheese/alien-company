#pragma once
// Session scope over the active level (game/active_level.h): the retail AI.exe plus an installed
// COMMANDS.PAK of the active level whose SHA-256 the level's generated manifest accepts. Replaces the
// TECH_COMMS-only tech_comms_scope check; for TECH_COMMS it is the same check (retail 42fd34d7 or
// the append-only Taylor 4e51d638, canonical 42fd34d7).
#include "game/active_level.h"
#include <string>

namespace aimp::level_scope {
using Digest=level_manifest::Digest;
inline constexpr Digest RetailExecutable={0xdd,0xe6,0x65,0x21,0x79,0x8a,0xae,0x8c,0x39,0xed,0x4e,0x7a,0x34,0x00,0xf5,0x61,0xfc,0xec,0xff,0xf8,0x36,0x19,0xd1,0x42,0x6b,0x9e,0x0c,0xed,0xf5,0x81,0x9a,0x90};
// DATA\ENV\PRODUCTION\<directory>\WORLD\COMMANDS.PAK, relative to the game directory.
inline std::string ArchivePath(const level_manifest::Manifest& m){
    return std::string("DATA\\ENV\\PRODUCTION\\")+m.directory+"\\WORLD\\COMMANDS.PAK";
}
// Only digests the generator verified for this level map to its canonical digest. This is not a
// generic mod bypass: an unknown archive (another mod, a patch) is refused.
inline bool Canonical(const level_manifest::Manifest& m,const Digest& archive,Digest& canonical){
    canonical={};if(!level_manifest::Accepts(m,archive))return false;
    canonical=m.canonical;return true;
}
template<class ReadHash> bool Verify(const level_manifest::Manifest& m,ReadHash read){
    Digest executable{},archive{},canonical{};const auto path=ArchivePath(m);
    return read("AI.exe",executable)&&executable==RetailExecutable&&
        read(path.c_str(),archive)&&Canonical(m,archive,canonical);
}
// The active level's canonical digest: the door epoch / recording manifest field.
inline const Digest& ActiveCanonical(){return active_level::Manifest().canonical;}
// Reads the installed files at explicit enable time, never asserted peer data (file_digest.h cache).
bool MatchesInstalled(const std::string& directory);
}
