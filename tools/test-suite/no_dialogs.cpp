// Linked into every offline test: a failed assert() or abort() prints to stderr and exits non-zero.
// The debug CRT's default is a modal "Debug Error!" box, which pops up on the user's desktop and hangs the
// test until somebody clicks it.
#include <initializer_list>
#include <crtdbg.h>
#include <stdlib.h>
#include <windows.h>
namespace {
struct NoDialogs {
    NoDialogs() {
        SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
        _set_error_mode(_OUT_TO_STDERR);
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
        for (int kind : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
            _CrtSetReportMode(kind, _CRTDBG_MODE_FILE);
            _CrtSetReportFile(kind, _CRTDBG_FILE_STDERR);
        }
    }
} noDialogs;
}