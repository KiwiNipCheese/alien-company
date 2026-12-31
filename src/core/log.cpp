#include "core/log.h"
#include "core/frame_cost.h"

#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace aimp {
namespace {
std::mutex g_mutex;
HANDLE     g_file = INVALID_HANDLE_VALUE;
HMODULE    g_self = nullptr;
WORD       g_lastDay = 0;     // the date of the last line, to mark a date change
// Twin testbed only (env AIMP_TWIN set): a second log whose lines carry a
// system-wide QPC millisecond clock, so the host's and client's logs can be
// merged into one timeline (tools/twin_timeline.py). That file keeps the
// unstamped line format.
FILE*      g_timeline = nullptr;
double     g_qpcToMs = 0.0;

// aimp.log survives a restart: each start moves it to aimp.1.log, aimp.1.log to
// aimp.2.log ... and drops the oldest, so a failed two-PC session's log is
// still there after the game is started again. [general] log_keep (0-20) sets
// how many; 0 overwrites aimp.log as before.
constexpr unsigned kDefaultKeep = 5, kMaxKeep = 20;

double TimelineMs()
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) * g_qpcToMs;
}

std::string Numbered(const std::string& dir, unsigned n)
{
    return dir + "\\aimp." + std::to_string(n) + ".log";
}

// Read before Config::Load (which logs): straight from aimp.ini.
unsigned KeepCount(const std::string& dir)
{
    const UINT keep = GetPrivateProfileIntA("general", "log_keep", kDefaultKeep, (dir + "\\aimp.ini").c_str());
    return keep > kMaxKeep ? kMaxKeep : keep;
}

// Best effort and bounded: a name that cannot move is skipped. aimp.log is
// opened with delete sharing (LogInit), so an earlier process of this build
// that still holds it (a relaunch overlapping its parent) does not block the
// move: its last lines simply land in aimp.1.log. An older build's handle
// does; then the file is copied instead and overwritten as before.
void Rotate(const std::string& dir, unsigned keep)
{
    const std::string current = dir + "\\aimp.log";
    if (!keep || GetFileAttributesA(current.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    DeleteFileA(Numbered(dir, keep).c_str());
    for (unsigned n = keep; n-- > 1;)
        MoveFileExA(Numbered(dir, n).c_str(), Numbered(dir, n + 1).c_str(), MOVEFILE_REPLACE_EXISTING);
    if (!MoveFileExA(current.c_str(), Numbered(dir, 1).c_str(), MOVEFILE_REPLACE_EXISTING))
        CopyFileA(current.c_str(), Numbered(dir, 1).c_str(), FALSE);
}

void WriteLocked(const char* text, int length)
{
    if (g_file == INVALID_HANDLE_VALUE || length <= 0) return;
    DWORD written = 0;
    WriteFile(g_file, text, static_cast<DWORD>(length), &written, nullptr);
}
} // namespace

std::string ModuleDir()
{
    if (!g_self)
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&ModuleDir), &g_self);

    char path[MAX_PATH] = {};
    GetModuleFileNameA(g_self, path, MAX_PATH);
    std::string s(path);
    const size_t slash = s.find_last_of("\\/");
    return slash == std::string::npos ? std::string(".") : s.substr(0, slash);
}

void LogInit()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file != INVALID_HANDLE_VALUE) return;

    const std::string dir = ModuleDir();
    const unsigned keep = KeepCount(dir);
    Rotate(dir, keep);
    const std::string path = dir + "\\aimp.log";
    g_file = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_file != INVALID_HANDLE_VALUE)
    {
        SYSTEMTIME t; GetLocalTime(&t);
        g_lastDay = t.wDay;
        char header[320];
        const int n = _snprintf_s(header, sizeof(header), _TRUNCATE,
            "=== Alien: Isolation Multiplayer -- session %04d-%02d-%02d %02d:%02d:%02d (pid %lu, tick %lu; "
            "each line: local time, t=GetTickCount; earlier runs kept as aimp.1.log..aimp.%u.log) ===\r\n",
            t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, GetCurrentProcessId(), GetTickCount(), keep);
        WriteLocked(header, n);
    }

    char twin[32] = {};
    if (GetEnvironmentVariableA("AIMP_TWIN", twin, sizeof(twin)) && twin[0])
    {
        LARGE_INTEGER freq;
        QueryPerformanceFrequency(&freq);
        g_qpcToMs = freq.QuadPart ? 1000.0 / static_cast<double>(freq.QuadPart) : 0.0;
        g_timeline = fopen((dir + "\\aimp-timeline.log").c_str(), "w");
        if (g_timeline)
        {
            fprintf(g_timeline, "%.3f %s pid=%lu timeline-begin\n", TimelineMs(), twin,
                    GetCurrentProcessId());
            fflush(g_timeline);
        }
    }
}

void LogShutdown()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file != INVALID_HANDLE_VALUE) { CloseHandle(g_file); g_file = INVALID_HANDLE_VALUE; }
    if (g_timeline) { fclose(g_timeline); g_timeline = nullptr; }
}

void LogLastLine(const char* line, unsigned length)
{
    const HANDLE file = g_file;
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(file, line, length, &written, nullptr);
    FlushFileBuffers(file);
}

void LogWrite(const char* level, const char* fmt, ...)
{
    frame_cost::Scope cost(frame_cost::Part::Log);
    char body[1024];
    va_list args;
    va_start(args, fmt);
    _vsnprintf_s(body, sizeof(body), _TRUNCATE, fmt, args);
    va_end(args);

    char line[1200];
    _snprintf_s(line, sizeof(line), _TRUNCATE, "[aimp][%s][%5lu] %s\n",
                level, GetCurrentThreadId(), body);

    OutputDebugStringA(line);

    // aimp.log lines start with the local wall-clock time (to line up two PCs'
    // logs asks both players to sync their clocks) and the
    // GetTickCount value that in-message ticks refer to. Tools search lines for
    // their text, so the prefix changes no parser.
    SYSTEMTIME t; GetLocalTime(&t);
    char stamped[1300];
    int length = _snprintf_s(stamped, sizeof(stamped), _TRUNCATE, "%02d:%02d:%02d.%03d t=%lu [aimp][%s][%5lu] %s\r\n",
                             t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, GetTickCount(),
                             level, GetCurrentThreadId(), body);
    if (length < 0) length = static_cast<int>(strlen(stamped));

    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file != INVALID_HANDLE_VALUE)
    {
        if (t.wDay != g_lastDay)
        {
            g_lastDay = t.wDay;
            char date[48];
            WriteLocked(date, _snprintf_s(date, sizeof(date), _TRUNCATE, "--- date %04d-%02d-%02d ---\r\n",
                                          t.wYear, t.wMonth, t.wDay));
        }
        WriteLocked(stamped, length);
    }
    if (g_timeline)
    {
        fprintf(g_timeline, "%.3f %s", TimelineMs(), line);
        fflush(g_timeline);
    }
}

} // namespace aimp
