#include "core/window_watch.h"
#include "core/log.h"
#include <atomic>

namespace aimp { namespace {
std::atomic<HWND> watched{nullptr};

void Note(HWND window, UINT message, WPARAM wp, const char* how) {
    if (message != WM_QUIT && window != watched.load()) return;
    const char* what = nullptr;
    switch (message) {
    case WM_CLOSE: what = "WM_CLOSE (the window is told to close)"; break;
    case WM_SYSCOMMAND: if ((wp & 0xFFF0) == SC_CLOSE) what = "SC_CLOSE (its close button, Alt+F4 or the taskbar)"; break;
    case WM_QUERYENDSESSION: what = "WM_QUERYENDSESSION (Windows signs out or shuts down)"; break;
    case WM_DESTROY: what = "WM_DESTROY (the window goes away)"; break;
    case WM_QUIT: what = "WM_QUIT (the game ends its message loop)"; break;
    default: break;
    }
    if (!what) return;
    HWND front = GetForegroundWindow(); DWORD frontProcess = 0; GetWindowThreadProcessId(front, &frontProcess);
    const DWORD from = InSendMessageEx(nullptr);
    AIMP_WARN("game window: %s, %s%s; the window in front belongs to %s", what, how,
        from & (ISMEX_SEND | ISMEX_NOTIFY | ISMEX_CALLBACK) ? " by another thread or program" : "",
        frontProcess == GetCurrentProcessId() ? "this game" : "another program");
}
LRESULT CALLBACK Posted(int code, WPARAM removed, LPARAM data) {
    if (code == HC_ACTION && removed == PM_REMOVE) { const auto& m = *reinterpret_cast<const MSG*>(data); Note(m.hwnd, m.message, m.wParam, "posted"); }
    return CallNextHookEx(nullptr, code, removed, data);
}
LRESULT CALLBACK Sent(int code, WPARAM current, LPARAM data) {
    if (code == HC_ACTION) { const auto& m = *reinterpret_cast<const CWPSTRUCT*>(data); Note(m.hwnd, m.message, m.wParam, "sent"); }
    return CallNextHookEx(nullptr, code, current, data);
}
// The status window: Windows ends the game with it.
BOOL WINAPI Console(DWORD event) {
    if (event == CTRL_CLOSE_EVENT || event == CTRL_LOGOFF_EVENT || event == CTRL_SHUTDOWN_EVENT)
        AIMP_WARN("the status window is closing (event %lu): Windows ends the game with it", event);
    return FALSE;
}
}  // namespace

void WindowWatchInstall(HWND window) {
    if (!window || watched.load()) return;
    DWORD process = 0; const DWORD thread = GetWindowThreadProcessId(window, &process);
    if (!thread || process != GetCurrentProcessId()) return;
    watched = window;
    if (HWND console = GetConsoleWindow()) {
        SetConsoleCtrlHandler(&Console, TRUE);
        if (HMENU menu = GetSystemMenu(console, FALSE)) DeleteMenu(menu, SC_CLOSE, MF_BYCOMMAND);   // no close button to hit by mistake
    }
    const HHOOK posted = SetWindowsHookExW(WH_GETMESSAGE, &Posted, nullptr, thread), sent = SetWindowsHookExW(WH_CALLWNDPROC, &Sent, nullptr, thread);
    AIMP_INFO("game window: close requests are logged (posted=%d sent=%d)", posted != nullptr, sent != nullptr);
}
}  // namespace aimp