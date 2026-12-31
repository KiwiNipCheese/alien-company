#pragma once
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include "core/version.h"

namespace aimp {
// Startup only, outside DllMain. One rolling aimp-startup.log next to the exe:
// every launch appends its stages (each line names its pid), so a short-lived
// Steam bootstrap process and the real game are both kept even when the real
// game replaces aimp.log. The first stage of a launch (reset) moves a file
// past kStartupTraceRollBytes to aimp-startup.1.log, so the folder holds two
// files, not one per launch (131 were left in one install). No logger mutex,
// persistent file handle, or destructor is involved.
constexpr DWORD kStartupTraceRollBytes = 256 * 1024;   // ~200 launches of 15 stages (~1.3 KB each)

inline void StartupTrace(const char* stage, bool reset = false)
{
    wchar_t path[MAX_PATH] = {};
    const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!length || length >= MAX_PATH) return;
    wchar_t* name = std::wcsrchr(path, L'\\');
    if (!name) return;
    ++name;
    const size_t room = MAX_PATH - (name - path);
    if (_snwprintf_s(name, room, _TRUNCATE, L"aimp-startup.log") < 0) return;
    if (reset)
    {
        WIN32_FILE_ATTRIBUTE_DATA info = {};
        if (GetFileAttributesExW(path, GetFileExInfoStandard, &info) &&
            (info.nFileSizeHigh || info.nFileSizeLow > kStartupTraceRollBytes))
        {
            wchar_t previous[MAX_PATH] = {};
            if (wcscpy_s(previous, path) == 0)
            {
                wchar_t* previousName = previous + (name - path);
                if (_snwprintf_s(previousName, room, _TRUNCATE, L"aimp-startup.1.log") >= 0)
                    MoveFileExW(path, previous, MOVEFILE_REPLACE_EXISTING);
            }
        }
    }
    HANDLE file = CreateFileW(path, FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    char line[256];
    const int size = _snprintf_s(line, sizeof(line), _TRUNCATE,
        "tick=%llu pid=%lu tid=%lu version=%s stage=%s\r\n",
        GetTickCount64(), GetCurrentProcessId(), GetCurrentThreadId(), AIMP_VERSION_STRING, stage);
    DWORD written = 0;
    if (size > 0) WriteFile(file, line, static_cast<DWORD>(size), &written, nullptr);
    CloseHandle(file);
}
}
