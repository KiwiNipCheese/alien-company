#include "game/intro_skip.h"

#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include "game/level_overlay.h"
#include "game/level_package.h"

#include <windows.h>
#include <intrin.h>
#include <cstring>
#include <string>
#include <vector>

namespace aimp {
namespace {

using PFN_CreateFileW        = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES,
                                               DWORD, DWORD, HANDLE);
using PFN_CreateFileA        = HANDLE(WINAPI*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES,
                                               DWORD, DWORD, HANDLE);
using PFN_GetFileAttributesW = DWORD(WINAPI*)(LPCWSTR);

PFN_CreateFileW        g_origCreateFileW = nullptr;
PFN_CreateFileA        g_origCreateFileA = nullptr;
PFN_GetFileAttributesW g_origGetAttrW    = nullptr;

int g_blocked = 0;

// Matched against the end of a path, case-insensitively. Deliberately only the
// three startup idents -- cutscenes and the attract loop are left alone.
const char* const kIntroMovies[] = {
    "AMD_IDENT.USM",
    "CA_IDENT.USM",
    "FOX_IDENT.USM",
};

bool EndsWithNoCase(const char* path, const char* suffix)
{
    const size_t lp = strlen(path), ls = strlen(suffix);
    if (ls > lp) return false;
    return _stricmp(path + (lp - ls), suffix) == 0;
}

// Reentrancy guard. Our own logging opens a file, which would re-enter these
// hooks; the name test would reject it, but the guard makes that impossible
// rather than merely unlikely.
thread_local bool t_inHook = false;

struct HookScope
{
    bool ok;
    HookScope() : ok(!t_inHook) { if (ok) t_inHook = true; }
    ~HookScope() { if (ok) t_inHook = false; }
};

bool ShouldBlock(const char* utf8Path)
{
    if (!utf8Path || !Config::Get().skipIntro) return false;
    for (const char* name : kIntroMovies)
        if (EndsWithNoCase(utf8Path, name))
            return true;
    // Twin testbed: a movie this PC does not have (core/config.h debugMovieMissing).
    const std::string& missing = Config::Get().debugMovieMissing;
    if (!missing.empty() && twin::Active() && EndsWithNoCase(utf8Path, missing.c_str())) return true;
    return false;
}

std::string Narrow(LPCWSTR w)
{
    if (!w) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return std::string();
    std::string s(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}

void NoteBlock(const char* path)
{
    ++g_blocked;
    if (g_blocked <= 8)   // one line per ident, not per retry
        AIMP_INFO("intro skip: reporting '%s' as missing", path);
}

// A whole packaged file, or one kept as pieces of the installed file (game/level_overlay.h).
HANDLE OpenPackaged(const std::string& packaged, const std::string& installed, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
                    DWORD disp, DWORD flags, HANDLE tmpl)
{
    if (installed.empty()) return g_origCreateFileA(packaged.c_str(), access, share, sa, disp, flags, tmpl);
    return LevelOverlayOpen(reinterpret_cast<CreateFileAFn>(g_origCreateFileA), packaged, installed, access, share, sa, disp, flags, tmpl);
}

HANDLE WINAPI CreateFileW_hook(LPCWSTR name, DWORD access, DWORD share,
                               LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    HookScope scope;
    if (scope.ok)
    {
        const std::string path = Narrow(name);
        if (ShouldBlock(path.c_str()))
        {
            NoteBlock(path.c_str());
            SetLastError(ERROR_FILE_NOT_FOUND);
            return INVALID_HANDLE_VALUE;
        }
        std::string packaged, installed;   // a level's packaged file instead of the installed one (game/level_package.h)
        if (LevelPackageRedirect(path.c_str(), access, disp, _ReturnAddress(), packaged, installed))
            return OpenPackaged(packaged, installed, access, share, sa, disp, flags, tmpl);
    }
    return g_origCreateFileW(name, access, share, sa, disp, flags, tmpl);
}

HANDLE WINAPI CreateFileA_hook(LPCSTR name, DWORD access, DWORD share,
                               LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl)
{
    HookScope scope;
    if (scope.ok && ShouldBlock(name))
    {
        NoteBlock(name);
        SetLastError(ERROR_FILE_NOT_FOUND);
        return INVALID_HANDLE_VALUE;
    }
    std::string packaged, installed;
    if (scope.ok && LevelPackageRedirect(name, access, disp, _ReturnAddress(), packaged, installed))
        return OpenPackaged(packaged, installed, access, share, sa, disp, flags, tmpl);
    return g_origCreateFileA(name, access, share, sa, disp, flags, tmpl);
}

// Some code paths check a file exists before opening it; if that check
// succeeds while the open fails, an engine can decide the disk is broken
// rather than the file merely absent. Keep the two answers consistent.
DWORD WINAPI GetFileAttributesW_hook(LPCWSTR name)
{
    HookScope scope;
    if (scope.ok)
    {
        const std::string path = Narrow(name);
        if (ShouldBlock(path.c_str()))
        {
            SetLastError(ERROR_FILE_NOT_FOUND);
            return INVALID_FILE_ATTRIBUTES;
        }
    }
    return g_origGetAttrW(name);
}

} // namespace

int IntroSkipBlockCount() { return g_blocked; }

bool InstallIntroSkip()
{
    if (!Config::Get().skipIntro && !LevelPackagesConfigured())
    {
        AIMP_INFO("intro skip disabled in config; no level packages");
        return true;
    }

    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    if (!k32)
    {
        AIMP_ERR("kernel32 not found -- cannot install intro skip");
        return false;
    }

    bool ok = true;
    ok &= HookFunction(reinterpret_cast<void*>(GetProcAddress(k32, "CreateFileW")),
                       &CreateFileW_hook, reinterpret_cast<void**>(&g_origCreateFileW));
    ok &= HookFunction(reinterpret_cast<void*>(GetProcAddress(k32, "CreateFileA")),
                       &CreateFileA_hook, reinterpret_cast<void**>(&g_origCreateFileA));
    ok &= HookFunction(reinterpret_cast<void*>(GetProcAddress(k32, "GetFileAttributesW")),
                       &GetFileAttributesW_hook, reinterpret_cast<void**>(&g_origGetAttrW));

    AIMP_INFO("file hooks installed: %s (intro idents skipped=%d, level packages=%d)",
              ok ? "OK" : "PARTIAL", Config::Get().skipIntro, LevelPackagesConfigured());
    return ok;
}

} // namespace aimp
