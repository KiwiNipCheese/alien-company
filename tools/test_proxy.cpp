// Loads the XInput proxy DLL in isolation and calls through a named and an
// ordinal-only export. This catches export-table and forwarding regressions
// without relaunching the game.
//
// Built as x86 to match the target. Usage:
//     test_proxy.exe <path-to-our-xinput1_3.dll>

#include <windows.h>
#include <Xinput.h>
#include <cstdio>

typedef DWORD (WINAPI* PFN_XInputGetState)(DWORD, XINPUT_STATE*);

bool ExpectedXInputResult(DWORD result)
{
    return result == ERROR_SUCCESS || result == ERROR_DEVICE_NOT_CONNECTED;
}

void FinishLoadedTest(int exitCode)
{
    // This DLL intentionally starts a long-lived game boot thread. Normal CRT
    // teardown can race that thread while unloading the test process. We have
    // already completed every assertion, so terminate the disposable harness
    // without running DLL detach callbacks.
    std::fflush(stdout);
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(exitCode));
}

int main(int argc, char** argv)
{
    const char* path = (argc > 1) ? argv[1] : "xinput1_3.dll";

    std::printf("--- loading %s ---\n", path);
    SetLastError(0);
    HMODULE module = LoadLibraryA(path);
    if (!module)
    {
        std::printf("FAIL LoadLibraryA: error %lu\n", GetLastError());
        return 1;
    }

    char loaded[MAX_PATH] = {};
    GetModuleFileNameA(module, loaded, MAX_PATH);
    std::printf("OK   resolved path = %s\n", loaded);

    PFN_XInputGetState getState = reinterpret_cast<PFN_XInputGetState>(
        GetProcAddress(module, "XInputGetState"));
    PFN_XInputGetState getStateEx = reinterpret_cast<PFN_XInputGetState>(
        GetProcAddress(module, MAKEINTRESOURCEA(100)));
    if (!getState || !getStateEx)
    {
        std::printf("FAIL missing export: named=%p ordinal100=%p error=%lu\n",
                    getState, getStateEx, GetLastError());
        FinishLoadedTest(2);
        return 2;
    }

    XINPUT_STATE state = {};
    const DWORD namedResult = getState(0, &state);
    const DWORD ordinalResult = getStateEx(0, &state);
    std::printf("OK   XInputGetState -> %lu\n", namedResult);
    std::printf("OK   ordinal 100    -> %lu\n", ordinalResult);

    const bool ok = ExpectedXInputResult(namedResult) &&
                    ExpectedXInputResult(ordinalResult);
    if (!ok)
    {
        std::printf("FAIL unexpected XInput result\n");
        FinishLoadedTest(3);
        return 3;
    }

    std::printf("OK   proxy forwarding is functional\n");
    FinishLoadedTest(0);
    return 0;
}
