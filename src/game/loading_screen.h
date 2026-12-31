#pragma once
#include <string>

namespace aimp {
// The game's loading screen stays up for at least 5 seconds of its own time, whatever the PC needs: its thread (43B0DA: comiss
// [screen+D0], 5.0) does not even begin to close it earlier, and the main thread sleeps in 422550 until it is closed. A level change
// shows two of them, one while the old level goes (wait at 3D9E69) and one while the new one comes (3DCC44): nine of the fourteen seconds of
// a change on this PC were that sleep, with nothing being loaded. Loading a save in the running
// game (3D630A) waits the same way, so the host's image did, too.
// The first of the two is only the loading sign ("ShowLoading"): nothing ever tells it that it is finished, the game waits for the end of
// its own animation, five seconds again. The second one has a flag for that (+C9, set with its pictures) and its thread then sends
// "LoadFinished" itself; the same flag is given to the first once the game has asked it to stop (134A798).
// In a session both players wait for the slower of two such changes, so there the minimum is short ([net] short_loading_screen, default 1);
// alone the game keeps its own.
void LoadingScreenInstall();
void LoadingScreenShort(bool on);       // session thread, every tick
std::string LoadingScreenJson();
}
