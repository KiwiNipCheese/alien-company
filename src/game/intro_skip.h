#pragma once

namespace aimp {

// ---------------------------------------------------------------------------
// Skips the unskippable startup idents (AMD, Creative Assembly, Fox) -- about
// 30 seconds before the main menu on every single launch.
//
// The movies are CRI Sofdec2 .USM files under DATA\UI\MOVIES, and the intro
// playlist lives inside UI.PAK. CRI is statically linked into AI.exe, so there
// is no CRI DLL to hook -- but it still reaches the disk through the ordinary
// Win32 file APIs, which AI.exe imports.
//
// So rather than touching any game file, we hook the file layer and report
// "not found" for exactly those three movies. The engine treats a missing
// movie as one it has finished playing and moves straight on. Nothing on disk
// changes, and setting skip_intro = 0 restores the idents immediately.
// ---------------------------------------------------------------------------
bool InstallIntroSkip();

// Number of intro-movie opens we have refused this session.
int IntroSkipBlockCount();

} // namespace aimp
