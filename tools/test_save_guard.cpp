// save_guard: blocks Steam Cloud writes through a fake ISteamRemoteStorage vtable.
#include "game/save_guard.h"
#include "core/log.h"
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

namespace aimp {
void LogWrite(const char*, const char*, ...) {}
}

namespace {
int writes = 0, forgets = 0, deletes = 0, streams = 0, reads = 0, closes = 0, cancels = 0;
unsigned inFlightDuringWrite = 0;
std::string lastName;

// The real interface is a C++ object whose methods are __thiscall; the guard
// calls originals through __fastcall (ecx = this, edx unused), so the doubles
// are written the same way.
bool __fastcall FileWrite(void*, void*, const char* name, const void*, int32_t)
{
    ++writes; lastName = name;
    inFlightDuringWrite = aimp::save_guard::Read().inFlight;   // seen from inside the original call
    return true;
}
int32_t __fastcall FileRead(void*, void*, const char*, void*, int32_t n) { ++reads; return n; }
bool __fastcall FileForget(void*, void*, const char*) { ++forgets; return true; }
bool __fastcall FileDelete(void*, void*, const char*) { ++deletes; return true; }
uint64_t __fastcall Other(void*, void*) { return 0; }
bool __fastcall FileExists(void*, void*, const char* name) { return !std::strcmp(name, "PROGRESSION.ais"); }
uint64_t __fastcall StreamOpen(void*, void*, const char*) { ++streams; return 42; }
bool __fastcall StreamClose(void*, void*, uint64_t handle) { ++closes; return handle == 42; }
bool __fastcall StreamCancel(void*, void*, uint64_t handle) { ++cancels; return handle == 42; }

void* table[12] = {reinterpret_cast<void*>(&FileWrite), reinterpret_cast<void*>(&FileRead),
                   reinterpret_cast<void*>(&FileForget), reinterpret_cast<void*>(&FileDelete),
                   reinterpret_cast<void*>(&Other), reinterpret_cast<void*>(&Other),
                   reinterpret_cast<void*>(&StreamOpen), reinterpret_cast<void*>(&Other),
                   reinterpret_cast<void*>(&StreamClose), reinterpret_cast<void*>(&StreamCancel),
                   reinterpret_cast<void*>(&FileExists), reinterpret_cast<void*>(&Other)};
struct Iface { void** vtbl; } storage{table};

using W = bool(__fastcall*)(void*, void*, const char*, const void*, int32_t);
using N = bool(__fastcall*)(void*, void*, const char*);
using S = uint64_t(__fastcall*)(void*, void*, const char*);
using E = bool(__fastcall*)(void*, void*, uint64_t);
bool Write(const char* name) { return reinterpret_cast<W>(storage.vtbl[0])(&storage, nullptr, name, "x", 1); }
bool Forget(const char* name) { return reinterpret_cast<N>(storage.vtbl[2])(&storage, nullptr, name); }
bool Delete(const char* name) { return reinterpret_cast<N>(storage.vtbl[3])(&storage, nullptr, name); }
uint64_t Stream(const char* name) { return reinterpret_cast<S>(storage.vtbl[6])(&storage, nullptr, name); }
bool Close(uint64_t handle) { return reinterpret_cast<E>(storage.vtbl[8])(&storage, nullptr, handle); }
bool Cancel(uint64_t handle) { return reinterpret_cast<E>(storage.vtbl[9])(&storage, nullptr, handle); }
} // namespace

int main()
{
    using namespace aimp;
    assert(!save_guard::Exists("PROGRESSION.ais"));
    assert(save_guard::Install(&storage));
    assert(save_guard::Exists("PROGRESSION.ais") && !save_guard::Exists("CHSV00.ais"));
    assert(save_guard::Read().installed && !save_guard::Blocked());
    assert(table[1] == reinterpret_cast<void*>(&FileRead));        // reads are never touched
    assert(table[10] == reinterpret_cast<void*>(&FileExists));          // nothing past FileWriteStreamCancel
    assert(save_guard::Read().inFlight == 0 && save_guard::Read().lastWriteTick == 0);

    // PROGRESSION.ais: nothing is written before this process has read it (game/progress_guard.h); any other file is as ever.
    assert(Write("PROGRESSION.ais") && writes == 0 && save_guard::Read().progressHeld == 1 && !save_guard::Read().progressRead);
    save_guard::NoteRead("CHSV01.ais", 9); save_guard::NoteRead("PROGRESSION.ais", 0); assert(Write("PROGRESSION.ais") && writes == 0);
    save_guard::NoteRead("PROGRESSION.ais", 10240); assert(!save_guard::HoldsProgress(&storage, "PROGRESSION.ais") && save_guard::Read().progressRead);
    // Pass-through while not blocked; each write is "in flight" inside the original.
    assert(Write("CHSV01.ais") && writes == 1 && lastName == "CHSV01.ais");
    assert(inFlightDuringWrite == 1);
    auto s = save_guard::Read();
    assert(s.inFlight == 0 && s.lastWriteTick != 0);
    assert(Forget("a") && Delete("b") && forgets == 1 && deletes == 1);
    // A pass-through stream stays open (in flight for a relaunch) until closed or cancelled.
    assert(Stream("c") == 42 && streams == 1 && save_guard::Read().openStreams == 1);
    assert(Close(42) && closes == 1 && save_guard::Read().openStreams == 0);
    assert(Stream("d") == 42 && save_guard::Read().openStreams == 1);
    assert(Cancel(42) && cancels == 1 && save_guard::Read().openStreams == 0);
    assert(!Close(~0ull) && closes == 1);                         // an invalid handle never reaches Steam

    // Blocked: nothing reaches the originals; callers still see success.
    save_guard::SetBlocked(true);
    const auto before = save_guard::Read().lastWriteTick;
    assert(Write("CHSV02.ais") && writes == 1);
    assert(Forget("PROGRESSION.ais") && Delete("CHSV01.ais") && forgets == 1 && deletes == 1);
    assert(Stream("big") == ~0ull && streams == 2);
    assert(!Close(~0ull) && !Cancel(~0ull) && closes == 1 && cancels == 1);
    s = save_guard::Read();
    assert(s.blocked && s.writes == 1 && s.deletes == 2 && s.streams == 1 && s.passed == 5);
    assert(s.inFlight == 0 && s.openStreams == 0 && s.lastWriteTick == before);   // dropped writes are never in flight
    assert(!std::strcmp(s.last, "big"));
    assert(save_guard::Json().find("\"writes\":1") != std::string::npos);
    assert(save_guard::Json().find("\"inFlight\":0") != std::string::npos);

    // Twin save capture: off by default (production): nothing kept, reads untouched.
    char buffer[64] = {};
    assert(save_guard::CapturedRead("CHSV00.ais", buffer, sizeof(buffer), 7) == 7 && save_guard::CapturedNewestCheckpointSlot() == -1);
    {
        char temp[MAX_PATH] = {};
        GetTempPathA(MAX_PATH, temp);
        char dir[MAX_PATH] = {};
        _snprintf_s(dir, sizeof(dir), _TRUNCATE, "%saimp-save-guard-test-%lu", temp, GetCurrentProcessId());
        save_guard::SetCaptureDirectory(dir, true);
        const auto write = reinterpret_cast<W>(storage.vtbl[0]);
        const char save[] = "IAAC-checkpoint-bytes";
        // A blocked CHSV00 write is kept and answers its own file; the newest slot follows.
        assert(write(&storage, nullptr, "CHSV00.ais", save, sizeof(save)) && writes == 1);
        assert(save_guard::Read().captured == 1 && save_guard::CapturedNewestCheckpointSlot() == 0);
        assert(save_guard::CapturedRead("CHSV00.ais", buffer, sizeof(buffer), -1) == int(sizeof(save)) && !std::memcmp(buffer, save, sizeof(save)));
        assert(save_guard::CapturedRead("CHSV00.ais", buffer, 4, -1) == 4);          // bounded by the caller's capacity
        assert(save_guard::CapturedRead("CHSV01.ais", buffer, sizeof(buffer), 9) == 9); // not kept: the original stands
        // PROGRESSION is kept but never moves the checkpoint slot; paths and other files are never kept.
        assert(write(&storage, nullptr, "PROGRESSION.ais", save, 4) && save_guard::CapturedNewestCheckpointSlot() == 0);
        for (const char* bad : {"..\\CHSV01.ais", "a/CHSV01.ais", "settings.cfg", "CHSV01.aisx", ".ais"})
            assert(write(&storage, nullptr, bad, save, 4) && save_guard::CapturedRead(bad, buffer, sizeof(buffer), 3) == 3);
        assert(save_guard::Read().captured == 2);
        assert(write(&storage, nullptr, "CHSV01.ais", save, 8) && save_guard::CapturedNewestCheckpointSlot() == 1);
        // A relaunched child keeps the captures (fresh=false) and re-reads the newest slot.
        save_guard::SetCaptureDirectory(dir, false);
        assert(save_guard::CapturedNewestCheckpointSlot() == 1 && save_guard::CapturedRead("CHSV00.ais", buffer, sizeof(buffer), -1) == int(sizeof(save)));
        // A fresh twin run starts empty.
        save_guard::SetCaptureDirectory(dir, true);
        assert(save_guard::CapturedNewestCheckpointSlot() == -1 && save_guard::CapturedRead("CHSV00.ais", buffer, sizeof(buffer), 5) == 5);
        save_guard::SetCaptureDirectory("", false);
        assert(save_guard::CapturedNewestCheckpointSlot() == -1);
        RemoveDirectoryA(dir);
    }
    // Idempotent install never double-wraps.
    assert(save_guard::Install(&storage));
    // A session with a source of its own: the CHSV files are its own newest save, whatever the disk says; other files are the disk's.
    {
        const auto write=reinterpret_cast<W>(storage.vtbl[0]);const char save[]="IAAC";
        char got[64]{};const char source[]="mission save 04";const char lift[]="left by the lift";
        assert(!save_guard::SessionKept()&&save_guard::SessionRead("CHSV01.ais",got,sizeof(got),9)==9);
        assert(write(&storage,nullptr,"CHSV00.ais",save,4)&&!save_guard::SessionKept());          // no such session: a dropped write is only dropped
        save_guard::SessionBegin(source,sizeof(source));assert(save_guard::SessionKept());
        for(const char* slot:{"CHSV00.ais","CHSV01.ais"}){std::memset(got,0,sizeof(got));assert(save_guard::SessionRead(slot,got,sizeof(got),9)==int(sizeof(source))&&!std::strcmp(got,source));}
        assert(save_guard::SessionRead("PROGRESSION.ais",got,sizeof(got),7)==7&&save_guard::SessionRead("MSSV04.ais",got,sizeof(got),7)==7);
        assert(write(&storage,nullptr,"PROGRESSION.ais",lift,8)&&save_guard::Read().sessionWrites==0);
        assert(write(&storage,nullptr,"CHSV00.ais",lift,int(sizeof(lift)))&&save_guard::Read().sessionWrites==1);
        for(const char* slot:{"CHSV00.ais","CHSV01.ais"}){std::memset(got,0,sizeof(got));assert(save_guard::SessionRead(slot,got,sizeof(got),-1)==int(sizeof(lift))&&!std::strcmp(got,lift));}
        assert(save_guard::SessionRead("CHSV01.ais",got,4,-1)==4&&save_guard::Read().sessionReads==5);   // bounded by the caller's buffer
        // Not blocked (a load that failed on the way, a new campaign): the disk's own answer, so that nothing foreign is read as the campaign's and written into it.
        save_guard::SetBlocked(false);assert(save_guard::SessionRead("CHSV01.ais",got,sizeof(got),9)==9&&!save_guard::NotSavedNow());
        // The twins' own block says nothing on the screen; one because of another world does, for a save, not for the progress file.
        save_guard::SetBlocked(true,false);assert(write(&storage,nullptr,"CHSV00.ais",lift,8)&&!save_guard::NotSavedNow());
        save_guard::SetBlocked(true);assert(write(&storage,nullptr,"PROGRESSION.ais",lift,8)&&!save_guard::NotSavedNow()&&write(&storage,nullptr,"CHSV01.ais",lift,8)&&save_guard::NotSavedNow());
        save_guard::SetBlocked(false);save_guard::SessionBegin(source,sizeof(source));assert(save_guard::Blocked());      // the block comes with it, not after it
        save_guard::SetBlocked(false);
    }
    save_guard::SetBlocked(false);
    assert(Write("CHSV03.ais") && writes == 2);
    // A twin whose friend has left co-op: its own saves are "allowed", and still nothing reaches the account.
    save_guard::SetTwinHold();
    assert(Write("CHSV00.ais") && writes == 2 && save_guard::Read().allowed == 1 && Forget("a") && Delete("b") && forgets == 1 && deletes == 1 && Stream("c") == ~0ull && streams == 2);
    save_guard::SetBlocked(true); assert(Write("CHSV00.ais") && writes == 2 && save_guard::Read().allowed == 1);
    // PROGRESSION under the hold: read, made here or unread, blocked or let through, it never reaches the storage. Nothing takes the hold back.
    assert(save_guard::Read().progressRead);
    for (const bool blocked : {true, false}) {
        save_guard::SetBlocked(blocked);
        for (const char* profile : {"", "none"}) { save_guard::SetTwinProfile(profile); assert(Write("PROGRESSION.ais") && Forget("PROGRESSION.ais") && Delete("PROGRESSION.ais") && writes == 2 && forgets == 1 && deletes == 1); }
    }
    save_guard::SetTwinProfile("");
    save_guard::SetBlocked(false);
    std::puts("save guard: pass-through, in-flight writes and streams, blocked writes/forgets/deletes/streams, twin save capture, idempotent install PASS");
    return 0;
}
