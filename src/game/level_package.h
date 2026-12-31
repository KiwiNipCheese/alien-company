#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace aimp {
// Level packages (level_package_policy.h): Taylor's complete model in a level that ships without it, served to AI.exe
// in place of the installed level files. [spawn] level_packages: the folder with one sub-folder per level (empty =
// <game>\aimp-packages, "off" = never). A level's package is verified whole (every SHA-256, packaged and installed)
// when AI.exe first opens one of its files; the verdict holds for the process and the packaged files stay open without
// write sharing, so what was verified is what is read. No package or any mismatch: the installed level, unchanged.
//
// Only opens made by AI.exe's own code are redirected. The mod's own reads (level identity, archive class) keep seeing
// the installed COMMANDS.PAK, so a PC with packages and one without carry the same canonical digest.
bool LevelPackagesConfigured();
// CreateFile hook: the packaged file to open instead of `path`, or false. `caller` = the hook's return address.
// `installed` is set when the packaged file is an overlay on the installed one (level_overlay.h LevelOverlayOpen), else cleared.
bool LevelPackageRedirect(const char* path,uint32_t access,uint32_t disposition,const void* caller,std::string& packaged,std::string& installed);
// Whether `level` ("TECH_RND") has a verified package, so AI.exe reads it in this process (verifies on the first call).
bool LevelPackageServed(const char* level);
// The files the check of `level`'s package will hash, installed and packaged; empty: no package, or the verdict is there already.
std::vector<std::string> LevelPackageFiles(const char* level);
// {"directory":"...","served":["TECH_RND"],"redirects":14,"last":"..."} for status.json.
std::string LevelPackageStatusJson();
}
