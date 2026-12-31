#include "core/crash_record.h"
#include "core/version.h"
#include <winternl.h>
#include <csignal>
#include <cstdlib>
#include <cstring>

namespace aimp::crash_record {
namespace {
// ---- set up at the start -------------------------------------------------------------------------------------------------------------------------
using CreateFn = NTSTATUS(NTAPI*)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
using QueryFn = NTSTATUS(NTAPI*)(HANDLE, PVOID, int, PVOID, SIZE_T, PSIZE_T);
using NtPathFn = BOOLEAN(NTAPI*)(PCWSTR, PUNICODE_STRING, PWSTR*, PVOID);
using SetFilterFn = LPTOP_LEVEL_EXCEPTION_FILTER(WINAPI*)(LPTOP_LEVEL_EXCEPTION_FILTER);
CreateFn g_create = nullptr;
QueryFn g_query = nullptr;
SetFilterFn g_setFilter = nullptr;      // the real one (the trampoline once hooked)
LogFn g_log = nullptr;
UNICODE_STRING g_path{};                // the NT name of aimp-crash.txt
HANDLE g_go = nullptr, g_done = nullptr;
DWORD g_writer = 0;
bool g_installed = false, g_armed = false;
void* volatile g_inner = nullptr;       // the filter there would be without this one
volatile LONG g_asked = 0, g_state = 0, g_records = 0;
constexpr DWORD kWaitMs = 3000;
constexpr DWORD kKeepBytes = 128 * 1024;

// ---- what the dying thread leaves for the writer --------------------------------------------------------------------------------------------------
struct Death {
    EXCEPTION_RECORD record;
    CONTEXT context;
    const char* what;                   // null: the exception says it
    uint32_t thread, stackBase;
} g_death;

struct Step { std::atomic<const char*> text{nullptr}; std::atomic<uint32_t> a{0}, b{0}, thread{0}; std::atomic<uint32_t> at{0}; } g_steps[16];
std::atomic<uint32_t> g_stepCount{0};
uint32_t Now() { return static_cast<uint32_t>(GetTickCount64()); }   // not GetTickCount: that is the session clock (core/session_clock.h)

// ---- the text -------------------------------------------------------------------------------------------------------------------------------------
char g_text[48 * 1024];
unsigned g_length = 0;
void Put(char c) { if (g_length < sizeof(g_text)) g_text[g_length++] = c; }
void Put(const char* s) { while (*s) Put(*s++); }
void Hex(uint32_t v, unsigned digits = 8) { while (digits--) Put("0123456789ABCDEF"[(v >> (digits * 4)) & 15]); }
void Dec(uint32_t v, unsigned least = 1)
{
    char t[10]; unsigned n = 0;
    do { t[n++] = char('0' + v % 10); v /= 10; } while (v);
    while (n < least) t[n++] = '0';
    while (n) Put(t[--n]);
}
void Line() { Put("\r\n"); }

// ReadProcessMemory on ourselves: a bad address is an answer, not a second exception.
bool Read(uint32_t at, void* out, SIZE_T bytes)
{
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(uintptr_t(at)), out, bytes, &got) && got == bytes;
}

struct Module { uint32_t base; char name[32]; } g_modules[40];
unsigned g_moduleCount = 0;
struct Region { uint32_t from, to; int module; bool code; uint32_t protect, type; } g_regions[96];
unsigned g_regionCount = 0, g_regionNext = 0;

int ModuleOf(uint32_t base)
{
    for (unsigned i = 0; i < g_moduleCount; ++i) if (g_modules[i].base == base) return int(i);
    if (g_moduleCount == 40) return -1;
    Module& m = g_modules[g_moduleCount];
    m.base = base; m.name[0] = 0;
    alignas(8) static uint8_t buffer[sizeof(UNICODE_STRING) + 1200];
    SIZE_T size = 0;
    // MemoryMappedFilenameInformation: the device path; only its last part is kept.
    if (g_query && g_query(GetCurrentProcess(), reinterpret_cast<void*>(uintptr_t(base)), 2, buffer, sizeof(buffer), &size) >= 0)
    {
        const auto& s = *reinterpret_cast<const UNICODE_STRING*>(buffer);
        const unsigned n = s.Length / 2; unsigned from = n;
        while (from && s.Buffer[from - 1] != L'\\') --from;
        unsigned k = 0;
        for (; from < n && k + 1 < sizeof(m.name); ++from) { const wchar_t c = s.Buffer[from]; m.name[k++] = c > 32 && c < 127 ? char(c) : '_'; }
        m.name[k] = 0;
    }
    if (!m.name[0]) memcpy(m.name, "module", 7);
    return int(g_moduleCount++);
}
const Region& RegionOf(uint32_t at)
{
    for (unsigned i = 0; i < g_regionCount; ++i) if (at >= g_regions[i].from && at < g_regions[i].to) return g_regions[i];
    const unsigned slot = g_regionCount < 96 ? g_regionCount++ : (g_regionNext++ % 96);
    Region& r = g_regions[slot];
    MEMORY_BASIC_INFORMATION m{};
    r = {at & ~0xFFFu, (at & ~0xFFFu) + 0x1000, -1, false, 0, 0};
    if (!VirtualQuery(reinterpret_cast<const void*>(uintptr_t(at)), &m, sizeof(m))) return r;
    r.from = uint32_t(uintptr_t(m.BaseAddress)); r.to = r.from + uint32_t(m.RegionSize);
    if (m.State != MEM_COMMIT) return r;
    r.protect = m.Protect; r.type = m.Type;
    r.code = (m.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
    if (m.Type == MEM_IMAGE) r.module = ModuleOf(uint32_t(uintptr_t(m.AllocationBase)));
    return r;
}
bool InModule(uint32_t at) { return at >= 0x10000 && RegionOf(at).module >= 0; }
void Place(uint32_t at)
{
    const auto& r = RegionOf(at);
    if (r.module < 0) return;
    Put(g_modules[r.module].name); Put('+'); Hex(at - g_modules[r.module].base);
}
// "AI.exe+0025FB9D" for a place in a module; for an object "-> AI.exe+00EF5D80", its first word (the vtable tells what it is).
void Explain(uint32_t value)
{
    if (value < 0x10000) return;
    if (InModule(value)) { Put("  "); Place(value); return; }
    uint32_t first = 0;
    if (Read(value, &first, 4) && InModule(first)) { Put("  -> "); Place(first); }
}
bool Same(const char* name, const char* lowered)
{
    while (*name && (*name >= 'A' && *name <= 'Z' ? *name + 32 : *name) == *lowered) { ++name; ++lowered; }
    return *name == *lowered;
}
// Is there a call right before it?
bool AfterCall(uint32_t at)
{
    uint8_t b[7];
    if (!Read(at - 7, b, 7)) return false;
    if (b[2] == 0xE8) return true;
    for (unsigned length = 2; length <= 7; ++length)
    {
        if (b[7 - length] != 0xFF) continue;
        const uint8_t modrm = b[8 - length], mod = modrm >> 6, rm = modrm & 7;
        if (((modrm >> 3) & 7) != 2) continue;
        unsigned need = 2 + (mod == 1 ? 1 : mod == 2 || (mod == 0 && rm == 5) ? 4 : 0) + (mod != 3 && rm == 4 ? 1 : 0);
        if (mod == 0 && rm == 4 && length == 7) need = 7;     // [index*4 + address]
        if (need == length) return true;
    }
    return false;
}

const char* Name(uint32_t code)
{
    switch (code)
    {
    case 0xC0000005: return "access violation";
    case 0xC00000FD: return "stack overflow";
    case 0xC000001D: return "illegal instruction";
    case 0xC0000094: return "integer division by zero";
    case 0xC0000374: return "heap corruption";
    case 0xC0000006: return "page could not be read from the disk";
    case 0xC0000025: return "exception that cannot be continued";
    case 0xC000008E: case 0xC0000090: case 0xC0000091: case 0xC0000093: return "floating point exception";
    case 0x80000003: return "breakpoint";
    case 0xE06D7363: return "C++ exception";
    default: return "exception";
    }
}
// The type of a thrown C++ object (x86 ThrowInfo: +0C types, +4 the first, +4 its type descriptor, +8 the decorated name).
void Thrown(uint32_t info)
{
    uint32_t types = 0, type = 0, descriptor = 0; char name[96]{};
    if (!Read(info + 0xC, &types, 4) || !Read(types + 4, &type, 4) || !Read(type + 4, &descriptor, 4) || !Read(descriptor + 8, name, sizeof(name) - 1)) return;
    Put(" of type ");
    for (const char* c = name; *c; ++c) Put(*c > 32 && *c < 127 ? *c : '_');
}

uint32_t g_exe[2]{}, g_own[2]{};         // base and size of the program and of this DLL
void Extent(uint32_t base, uint32_t (&out)[2])
{
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(uintptr_t(base));
    out[0] = base; out[1] = reinterpret_cast<const IMAGE_NT_HEADERS*>(uintptr_t(base) + dos->e_lfanew)->OptionalHeader.SizeOfImage;
}
// The places on a stack that follow a call: one line each, or all in one line and only the game's and the mod's.
unsigned Returns(uint32_t esp, uint32_t top, unsigned most, unsigned mostOther, bool oneLine)
{
    unsigned game = 0, other = 0;
    static uint32_t page[1024];
    for (uint32_t at = esp & ~3u; at < top && at - esp < 0x40000 && game < most;)
    {
        const uint32_t words = ((at | 0xFFF) + 1 - at) / 4;
        if (!Read(at, page, words * 4)) break;
        for (uint32_t i = 0; i < words && game < most; ++i)
        {
            const uint32_t v = page[i];
            if (at + i * 4 >= top || v < 0x10000) continue;
            if (oneLine && uint32_t(v - g_exe[0]) >= g_exe[1] && uint32_t(v - g_own[0]) >= g_own[1]) continue;      // sixty stacks in three seconds: only these two are looked up
            const auto r = RegionOf(v);
            if (r.module < 0 || !r.code || !AfterCall(v)) continue;
            const char* name = g_modules[r.module].name;
            const bool ours = oneLine || Same(name, "ai.exe") || Same(name, "xinput1_3.dll");
            if (ours) ++game; else if (++other > mostOther) continue;
            if (oneLine) { Put(' '); if (uint32_t(v - g_exe[0]) >= g_exe[1]) Put(name); Put('+'); Hex(v - g_modules[r.module].base, 6); continue; }
            Put("  esp+"); Hex(at + i * 4 - esp, 5); Put("  "); Put(name); Put('+'); Hex(v - g_modules[r.module].base); Line();
        }
        at += words * 4;
    }
    return game;
}
// The files being finished (game/file_reader_note.h), one row a thread. Name and owner are copied: by the time of the record both may belong to somebody else.
struct FileRow { std::atomic<uint32_t> thread{0}; uint32_t object = 0, owner = 0, type = 0, callback = 0; char name[64]{}; };
FileRow g_files[16];
// What the registers point at, and the file the dead thread was finishing.
void Objects(const CONTEXT& c)
{
    const struct { const char* name; uint32_t value; } of[] = {{"esi", c.Esi}, {"edi", c.Edi}, {"ecx", c.Ecx}, {"ebx", c.Ebx}};
    for (unsigned k = 0; k < 4; ++k)
    {
        const uint32_t at = of[k].value; uint32_t words[12]; bool twice = false;
        for (unsigned j = 0; j < k; ++j) twice |= of[j].value == at;
        if (twice || at < 0x10000 || (at & 3) || InModule(at) || !Read(at, words, sizeof(words))) continue;
        Line(); Put("memory at "); Put(of[k].name); Line();
        for (unsigned i = 0; i < 12; ++i) { Put("  +"); Hex(i * 4, 2); Put(' '); Hex(words[i]); Explain(words[i]); Line(); }
    }
    for (const auto& f : g_files)
    {
        if (f.thread.load() != g_death.thread) continue;
        Line(); Put("file this thread was finishing: "); Put(f.name[0] ? f.name : "?"); Put(", object "); Hex(f.object); Put(", owner "); Hex(f.owner);
        Put(" of type "); if (InModule(f.type)) Place(f.type); else Hex(f.type);
        Put(", which wants called "); if (InModule(f.callback)) Place(f.callback); else Hex(f.callback);
        uint32_t state[4]{};
        if (Read(f.object + 0x52C, state, sizeof(state))) { Put("; object +52C now"); for (const uint32_t v : state) { Put(' '); Hex(v); } }
        Line();
    }
}
// What every other thread was doing. Written after the record itself is on the disk: whoever freed the memory another thread died of is still near it.
using NextThreadFn = NTSTATUS(NTAPI*)(HANDLE, HANDLE, ACCESS_MASK, ULONG, ULONG, PHANDLE);
NextThreadFn g_nextThread = nullptr;
void Save();
void Others()
{
    g_length = 0; if (!g_nextThread) return;
    Put("other threads at that moment (thread: where, then the return addresses on its stack; +offset is in AI.exe)"); Line(); Save(); g_length = 0;
    HANDLE last = nullptr;
    for (unsigned n = 0; n < 200; ++n)
    {
        HANDLE next = nullptr;
        const bool more = g_nextThread(GetCurrentProcess(), last, THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_LIMITED_INFORMATION, 0, 0, &next) >= 0;
        if (last) CloseHandle(last);
        last = next; if (!more) break;
        const DWORD id = GetThreadId(next);
        if (id == g_writer || id == g_death.thread || g_length > sizeof(g_text) - 2048) continue;
        if (SuspendThread(next) == DWORD(-1)) continue;
        static CONTEXT c; c = {}; c.ContextFlags = CONTEXT_CONTROL;
        const unsigned mark = g_length;
        if (GetThreadContext(next, &c))
        {
            Put("  "); Dec(id); if (id == g_phaseThread.load()) Put(" (session)"); Put(": ");
            if (InModule(c.Eip)) Place(c.Eip); else Hex(c.Eip);
            Put(" <-"); if (!Returns(c.Esp, RegionOf(c.Esp).to, 12, 0, true)) g_length = mark; else Line();
        }
        ResumeThread(next);
        if (g_length) { Save(); g_length = 0; }                  // line by line: the dying thread waits 3 s, and one record had none of them
    }
    if (last) CloseHandle(last);
    Line();
}

void Compose()
{
    g_length = 0; g_moduleCount = g_regionCount = g_regionNext = 0;
    const auto& e = g_death.record; const auto& c = g_death.context;
    SYSTEMTIME t; GetLocalTime(&t);
    Put("=== crash "); Dec(t.wYear, 4); Put('-'); Dec(t.wMonth, 2); Put('-'); Dec(t.wDay, 2); Put(' ');
    Dec(t.wHour, 2); Put(':'); Dec(t.wMinute, 2); Put(':'); Dec(t.wSecond, 2); Put('.'); Dec(t.wMilliseconds, 3);
    Put(", AIMP " AIMP_VERSION_STRING " (" AIMP_BUILD_STAMP "), process "); Dec(GetCurrentProcessId()); Put(" ==="); Line();

    Put("what: ");
    if (g_death.what) Put(g_death.what);
    else
    {
        Put(Name(e.ExceptionCode));
        if ((e.ExceptionCode == 0xC0000005 || e.ExceptionCode == 0xC0000006) && e.NumberParameters >= 2)
        {
            Put(e.ExceptionInformation[0] == 8 ? ", EXECUTE of " : e.ExceptionInformation[0] ? ", write to " : ", read of ");
            Hex(uint32_t(e.ExceptionInformation[1]));
        }
        if (e.ExceptionCode == 0xE06D7363 && e.NumberParameters >= 3) Thrown(uint32_t(e.ExceptionInformation[2]));
        Put(" (code "); Hex(e.ExceptionCode); Put(", flags "); Hex(e.ExceptionFlags, 2);
        for (DWORD i = 0; i < e.NumberParameters && i < 4; ++i) { Put(", "); Hex(uint32_t(e.ExceptionInformation[i])); }
        Put(')');
    }
    Line();
    Put("at: "); Hex(c.Eip);
    if (InModule(c.Eip)) { Put(' '); Place(c.Eip); }
    else { const auto& r = RegionOf(c.Eip); Put(" (in no module; memory protection "); Hex(r.protect, 3); Put(", type "); Hex(r.type); Put(')'); }
    Line();
    Put("thread: "); Dec(g_death.thread); Put(g_death.thread == g_phaseThread.load() ? " (the one that runs the session)" : ""); Line();
    Put("mod: "); Put(g_phase.load()); Line();

    Line(); Put("registers"); Line();
    const struct { const char* name; uint32_t value; } registers[] = {{"eax", c.Eax}, {"ebx", c.Ebx}, {"ecx", c.Ecx}, {"edx", c.Edx},
        {"esi", c.Esi}, {"edi", c.Edi}, {"ebp", c.Ebp}, {"esp", c.Esp}, {"efl", c.EFlags}};
    for (const auto& r : registers) { Put("  "); Put(r.name); Put(' '); Hex(r.value); if (r.name[0] != 'e' || r.name[1] != 'f') Explain(r.value); Line(); }

    if (!InModule(c.Eip))
    {
        Line(); Put("memory at eip"); Line();
        for (unsigned i = 0; i < 8; ++i) { uint32_t v = 0; if (!Read(c.Eip + i * 4, &v, 4)) break; Put("  +"); Hex(i * 4, 2); Put(' '); Hex(v); Explain(v); Line(); }
    }
    Line(); Put("memory at esp"); Line();
    for (unsigned i = 0; i < 48; ++i) { uint32_t v = 0; if (!Read(c.Esp + i * 4, &v, 4)) break; Put("  +"); Hex(i * 4, 3); Put(' '); Hex(v); Explain(v); Line(); }

    Objects(c);

    // The stack is searched, not walked: the game's code keeps no frame pointers. So old ones are among them.
    Line(); Put("return addresses on the stack (newest first; some may be left over)"); Line();
    const uint32_t top = g_death.stackBase > c.Esp && g_death.stackBase - c.Esp < 0x1000000 ? g_death.stackBase : c.Esp + 0x4000;
    Returns(c.Esp, top, 48, 24, false);

    Line(); Put("last steps of the mod (newest first)"); Line();
    const uint32_t count = g_stepCount.load(), now = Now();
    for (uint32_t i = 0; i < 16 && i < count; ++i)
    {
        const auto& s = g_steps[(count - 1 - i) % 16]; const char* text = s.text.load();
        if (!text) continue;
        Put("  "); Dec(now - s.at.load()); Put(" ms ago, thread "); Dec(s.thread.load()); Put(": "); Put(text); Put(' '); Hex(s.a.load()); Put(' '); Hex(s.b.load()); Line();
    }
    Line(); Put("modules named above"); Line();
    for (unsigned i = 0; i < g_moduleCount; ++i) { Put("  "); Hex(g_modules[i].base); Put(' '); Put(g_modules[i].name); Line(); }
    Line();
}
void Save()
{
    OBJECT_ATTRIBUTES a; InitializeObjectAttributes(&a, &g_path, OBJ_CASE_INSENSITIVE, nullptr, nullptr);
    IO_STATUS_BLOCK io{}; HANDLE file = nullptr;
    // FILE_OPEN_IF, append; synchronous, written through, not a folder.
    if (g_create(&file, FILE_APPEND_DATA | SYNCHRONIZE, &a, &io, nullptr, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                 3, 0x20 | 0x40 | 0x2, nullptr, 0) < 0) return;
    DWORD written = 0;
    WriteFile(file, g_text, g_length, &written, nullptr);
    CloseHandle(file);
}
void LogLine()
{
    if (!g_log) return;
    g_length = 0;
    Put("*** the game crashed: "); Put(g_death.what ? g_death.what : Name(g_death.record.ExceptionCode)); Put(' '); Hex(g_death.record.ExceptionCode); Put(" at ");
    if (InModule(g_death.context.Eip)) Place(g_death.context.Eip); else Hex(g_death.context.Eip);
    Put("; see aimp-crash.txt ***"); Line();
    g_log(g_text, g_length);
}
DWORD WINAPI Writer(void*)
{
    if (WaitForSingleObject(g_go, INFINITE) != WAIT_OBJECT_0) return 0;
    Compose(); Save(); InterlockedIncrement(&g_records); LogLine();
    Others(); Save();
    SetEvent(g_done);
    return 0;
}

// On the dying thread, possibly with one page of stack left: no locals of any size, no calls but the waits.
void Hand(const EXCEPTION_RECORD& record, const CONTEXT& context, const char* what)
{
    if (GetCurrentThreadId() == g_writer) return;
    if (InterlockedCompareExchange(&g_state, 1, 0) == 0)
    {
        g_death.record = record; g_death.context = context; g_death.what = what;
        g_death.thread = GetCurrentThreadId(); g_death.stackBase = __readfsdword(4);
        SetEvent(g_go);
    }
    WaitForSingleObject(g_done, kWaitMs);    // a second dying thread waits too: it would end the process under the writer
}
LONG WINAPI Filter(EXCEPTION_POINTERS* e)
{
    if (e && e->ExceptionRecord && e->ContextRecord) Hand(*e->ExceptionRecord, *e->ContextRecord, nullptr);
    const auto next = reinterpret_cast<LPTOP_LEVEL_EXCEPTION_FILTER>(g_inner);
    return next ? next(e) : EXCEPTION_CONTINUE_SEARCH;
}
LPTOP_LEVEL_EXCEPTION_FILTER WINAPI SetFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter)
{
    InterlockedExchange(&g_asked, 1);
    return reinterpret_cast<LPTOP_LEVEL_EXCEPTION_FILTER>(InterlockedExchangePointer(&g_inner, reinterpret_cast<void*>(filter)));
}
// This DLL's own CRT ends the process with __fastfail, which no filter sees: abort() (std::terminate, a pure virtual call) and a bad argument.
CONTEXT g_here; EXCEPTION_RECORD g_hereRecord;
void Here(const char* what)
{
    RtlCaptureContext(&g_here);
    g_hereRecord = {}; g_hereRecord.ExceptionCode = 0xC0000409;
    Hand(g_hereRecord, g_here, what);
}
void __cdecl Aborted(int) { Here("abort() in the mod (a C++ exception nobody caught, or a pure virtual call)"); }   // abort() goes on when this returns
void BadArgument(const wchar_t* a, const wchar_t* b, const wchar_t* c, unsigned d, uintptr_t e)
{
    Here("a C runtime function of the mod got a bad argument");
    _invoke_watson(a, b, c, d, e);                                       // what the CRT does without a handler
}
} // namespace

void Note(const char* literal, uint32_t a, uint32_t b)
{
    auto& s = g_steps[g_stepCount.fetch_add(1, std::memory_order_relaxed) % 16];
    s.text.store(nullptr, std::memory_order_relaxed);
    s.a.store(a, std::memory_order_relaxed); s.b.store(b, std::memory_order_relaxed);
    s.thread.store(GetCurrentThreadId(), std::memory_order_relaxed); s.at.store(Now(), std::memory_order_relaxed);
    s.text.store(literal, std::memory_order_release);
}
int FileBegin(uint32_t object, uint32_t owner, uint32_t ownerType, uint32_t callback, const char* path, unsigned size)
{
    const uint32_t self = GetCurrentThreadId();
    for (int i = 0; i < int(sizeof(g_files) / sizeof(g_files[0])); ++i)
    {
        auto& f = g_files[i]; uint32_t none = 0;
        if (f.thread.load(std::memory_order_relaxed) || !f.thread.compare_exchange_strong(none, self)) continue;
        f.object = object; f.owner = owner; f.type = ownerType; f.callback = callback;
        unsigned from = 0, n = 0, k = 0;
        for (; n < size && path[n]; ++n) if (path[n] == '\\' || path[n] == '/') from = n + 1;
        for (; from < n && k + 1 < sizeof(f.name); ++from) f.name[k++] = path[from] > 32 && path[from] < 127 ? path[from] : '_';
        f.name[k] = 0;
        return i;
    }
    return -1;
}
void FileEnd(int slot) { if (slot >= 0) g_files[slot].thread.store(0, std::memory_order_release); }
unsigned Records() { return unsigned(g_records); }

bool Install(const char* folder, HookFn hook, LogFn log)
{
    if (g_installed || !folder) return g_installed;
    const HMODULE nt = GetModuleHandleW(L"ntdll.dll"), base = GetModuleHandleW(L"kernelbase.dll");
    g_create = reinterpret_cast<CreateFn>(GetProcAddress(nt, "NtCreateFile"));
    g_query = reinterpret_cast<QueryFn>(GetProcAddress(nt, "NtQueryVirtualMemory"));
    const auto toNt = reinterpret_cast<NtPathFn>(GetProcAddress(nt, "RtlDosPathNameToNtPathName_U"));
    MEMORY_BASIC_INFORMATION own{}; VirtualQuery(reinterpret_cast<const void*>(&Install), &own, sizeof(own));
    Extent(uint32_t(uintptr_t(GetModuleHandleW(nullptr))), g_exe); Extent(uint32_t(uintptr_t(own.AllocationBase)), g_own);
    g_nextThread = reinterpret_cast<NextThreadFn>(GetProcAddress(nt, "NtGetNextThread"));
    if (!g_create || !toNt) return false;

    static wchar_t path[MAX_PATH + 32];
    const int n = MultiByteToWideChar(CP_ACP, 0, folder, -1, path, MAX_PATH);
    if (n <= 1) return false;
    wcscpy_s(path + n - 1, 32, L"\\aimp-crash.txt");
    WIN32_FILE_ATTRIBUTE_DATA old{};
    if (GetFileAttributesExW(path, GetFileExInfoStandard, &old) && (old.nFileSizeHigh || old.nFileSizeLow > kKeepBytes)) DeleteFileW(path);
    if (!toNt(path, &g_path, nullptr, nullptr)) return false;           // its buffer stays for the life of the process

    g_go = CreateEventW(nullptr, TRUE, FALSE, nullptr); g_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_go || !g_done) return false;
    const HANDLE writer = CreateThread(nullptr, 256 * 1024, &Writer, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, &g_writer);
    if (!writer) return false;
    CloseHandle(writer);
    g_log = log;
    g_setFilter = &SetUnhandledExceptionFilter;
    void* real = base ? reinterpret_cast<void*>(GetProcAddress(base, "SetUnhandledExceptionFilter")) : nullptr;
    void* trampoline = nullptr;
    if (hook && real && hook(real, reinterpret_cast<void*>(&SetFilter), &trampoline) && trampoline) g_setFilter = reinterpret_cast<SetFilterFn>(trampoline);
    signal(SIGABRT, &Aborted);
    _set_invalid_parameter_handler(&BadArgument);
    return g_installed = true;
}
bool Arm()
{
    if (!g_installed) return false;
    if (g_armed) return true;
    const auto before = g_setFilter(&Filter);
    if (before != &Filter && !g_asked) InterlockedExchangePointer(&g_inner, reinterpret_cast<void*>(before));
    return g_armed = true;
}
}