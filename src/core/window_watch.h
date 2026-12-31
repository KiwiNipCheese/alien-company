#pragma once
#include <windows.h>

// Who told the game to close? A game was gone and neither log said why. Logs every request that
// reaches the game's window: WM_CLOSE (and the title bar's or Alt+F4's SC_CLOSE), the end of the Windows session, WM_QUIT.
// Observes only.
namespace aimp {
void WindowWatchInstall(HWND window);
}