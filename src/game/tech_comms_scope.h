#pragma once
// TECH_COMMS specifics that are not per-level manifest data: which TECH_COMMS archive this PC has
// (stock or the append-only Taylor package from tools/character-assets), for [spawn]
// remote_appearance = auto and the twin's --stock-side. The session scope check itself is
// level_scope (game/level_scope.h) over the active level's generated manifest.
#include "game/level_scope.h"
#include <array>
#include <cstdint>
#include <string>

namespace aimp::tech_comms_scope {
using Digest=level_manifest::Digest;
inline constexpr const level_manifest::Manifest& Level=level_manifest::gen_TECH_COMMS::Value;
inline constexpr Digest RetailExecutable=level_scope::RetailExecutable;
// Canonical retail TECH_COMMS digest (generated manifest; tools/level-manifest/policy.json).
inline constexpr Digest Manifest=level_manifest::gen_TECH_COMMS::Value.canonical;
inline constexpr Digest TaylorArchive={0x4e,0x51,0xd6,0x38,0x31,0x5c,0x56,0x95,0x6f,0xf3,0xed,0xca,0x59,0x5e,0xb6,0x57,0x92,0x98,0x8d,0x70,0x07,0xe5,0xbf,0xf3,0xf0,0x25,0xc3,0x06,0x81,0x5a,0x4e,0xfe};
inline constexpr char ArchivePath[]="DATA\\ENV\\PRODUCTION\\TECH_COMMS\\WORLD\\COMMANDS.PAK";

inline bool CanonicalManifest(const Digest& archive,Digest& canonical){return level_scope::Canonical(Level,archive,canonical);}
template<class ReadHash> bool Verify(ReadHash read){return level_scope::Verify(Level,read);}

// Which TECH_COMMS COMMANDS.PAK this PC has. Taylor = the append-only package
// tools/character-assets installs (DisplayModel:TAYLOR 6D1DCF62 registered);
// Stock = the shipped archive. Decides [spawn] remote_appearance = auto.
enum class ArchiveKind : uint8_t { Unreadable=0, Unknown=1, Stock=2, Taylor=3 };
inline ArchiveKind ClassifyArchive(const Digest& archive){
    return archive==Manifest?ArchiveKind::Stock:archive==TaylorArchive?ArchiveKind::Taylor:ArchiveKind::Unknown;
}
inline const char* ArchiveKindName(ArchiveKind kind){
    switch(kind){
    case ArchiveKind::Stock:return "stock";
    case ArchiveKind::Taylor:return "taylor";
    case ArchiveKind::Unknown:return "unknown";
    default:return "unreadable";
    }
}
// Hashes <directory>\ArchivePath once per process and caches the class.
ArchiveKind InstalledArchive(const std::string& directory);
}
