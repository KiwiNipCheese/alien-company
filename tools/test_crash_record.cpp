// core/crash_record.h: what is written when the process dies, and that the death itself is unchanged. The test starts itself again as the
// process that dies ("die <how> <folder>"); dialogs and Windows' own reports are off there.
#include "core/crash_record.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <windows.h>
using namespace aimp;
namespace {
DWORD WINAPI Busy(void*) { for (;;) Sleep(20); }
void Die(const char* how, const char* folder)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    if (!crash_record::Install(folder, nullptr, nullptr) || !crash_record::Arm()) exit(90);
    crash_record::Phase("test phase");
    crash_record::Note("test step", 0x11, 0x22);
    crash_record::FileEnd(crash_record::FileBegin(1, 2, 3, 4, "done.bin", 9));
    if (crash_record::FileBegin(0x10, 0x20, uint32_t(uintptr_t(&Die)), 0, "C:\\Users\\somebody\\DATA\\level one.pak", 0x104) < 0) exit(94);
    CloseHandle(CreateThread(nullptr, 0, &Busy, nullptr, 0, nullptr)); Sleep(50);
    // Handled by somebody: nothing may be written.
    __try { *reinterpret_cast<volatile int*>(4) = 1; } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (crash_record::Records()) exit(91);
    if (!strcmp(how, "none")) exit(0);
    if (!strcmp(how, "heap"))      // the crash: into data
    {
        auto* data = static_cast<uint32_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        data[0] = uint32_t(uintptr_t(&Die));
        reinterpret_cast<void (*)()>(data)();
    }
    if (!strcmp(how, "write")) *reinterpret_cast<volatile int*>(0x44) = 1;
    if (!strcmp(how, "abort")) { _set_abort_behavior(_CALL_REPORTFAULT, _WRITE_ABORT_MSG | _CALL_REPORTFAULT); abort(); }
    exit(92);
}
DWORD Run(const char* self, const char* how, const std::string& folder)
{
    std::string line = std::string("\"") + self + "\" die " + how + " \"" + folder + "\"";
    STARTUPINFOA s{sizeof(s)}; PROCESS_INFORMATION p{};
    assert(CreateProcessA(self, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &s, &p));
    assert(WaitForSingleObject(p.hProcess, 20000) == WAIT_OBJECT_0);
    DWORD code = 0; GetExitCodeProcess(p.hProcess, &code); CloseHandle(p.hProcess); CloseHandle(p.hThread);
    return code;
}
std::string Take(const std::string& file)
{
    std::string text; FILE* f = fopen(file.c_str(), "rb"); if (!f) return text;
    char b[4096]; for (size_t n; (n = fread(b, 1, sizeof(b), f)) > 0;) text.append(b, n);
    fclose(f); DeleteFileA(file.c_str()); return text;
}
bool Has(const std::string& text, const char* what) { const bool ok = text.find(what) != std::string::npos; if (!ok) fprintf(stderr, "missing: %s\n%s\n", what, text.c_str()); return ok; }
}
int main(int argc, char** argv)
{
    if (argc == 4 && !strcmp(argv[1], "die")) { Die(argv[2], argv[3]); return 93; }
    char self[MAX_PATH]{}, temp[MAX_PATH]{}; GetModuleFileNameA(nullptr, self, MAX_PATH); GetTempPathA(MAX_PATH, temp);
    const std::string folder = std::string(temp) + "aimp_crash_test_" + std::to_string(GetCurrentProcessId()), file = folder + "\\aimp-crash.txt";
    assert(CreateDirectoryA(folder.c_str(), nullptr));

    assert(Run(self, "none", folder) == 0 && GetFileAttributesA(file.c_str()) == INVALID_FILE_ATTRIBUTES);

    assert(Run(self, "heap", folder) == 0xC0000005);          // the same end as without the record
    auto text = Take(file);
    assert(Has(text, "EXECUTE of ") && Has(text, "in no module") && Has(text, "memory at eip") && Has(text, "memory at esp"));
    assert(Has(text, "mod: test phase") && Has(text, "test step 00000011 00000022"));
    assert(Has(text, "return addresses on the stack") && Has(text, "test_crash_record.exe+"));
    assert(Has(text, "file this thread was finishing: level_one.pak, object 00000010, owner 00000020 of type ") && text.find("done.bin") == std::string::npos);
    assert(Has(text, ": ntdll.dll+") && Has(text, " <- +"));                 // the thread that sleeps, and where it came from
    assert(Has(text, "other threads at that moment") && text.find("other threads") > text.find("last steps of the mod"));      // after the record itself
    assert(text.find(":\\") == std::string::npos && text.find("Users") == std::string::npos);

    assert(Run(self, "write", folder) == 0xC0000005);
    text = Take(file);
    assert(Has(text, "write to 00000044") && Has(text, "at: ") && text.find("in no module") == std::string::npos);

    assert(Run(self, "abort", folder) == 0xC0000409);
    assert(Has(Take(file), "abort() in the mod"));

    RemoveDirectoryA(folder.c_str());
    puts("crash_record: ok");
    return 0;
}