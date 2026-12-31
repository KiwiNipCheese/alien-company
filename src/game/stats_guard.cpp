#include "game/stats_guard.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>

namespace aimp::stats_guard {
namespace {
// STEAMUSERSTATS_INTERFACE_VERSION011 (AI.exe's steam_api.dll), thiscall methods reached through __fastcall (ecx = this, edx unused): 0 RequestCurrentStats, 1/2 GetStat,
// 3/4 SetStat (int, float: four bytes each), 5 UpdateAvgRateStat (name, float, double), 6 GetAchievement, 7 SetAchievement, 8 ClearAchievement,
// 9 GetAchievementAndUnlockTime, 10 StoreStats, 11 GetAchievementIcon, 12 GetAchievementDisplayAttribute, 13 IndicateAchievementProgress (name, now, of).
std::atomic<bool> installed{false}, failed{false};
std::atomic<unsigned> stats_{0}, achievements{0}, stores{0};
void Say(const char* what, const char* name) { AIMP_INFO("stats guard: %s %s is kept from Steam", what, name ? name : "?"); }
bool __fastcall SetStat(void*, void*, const char*, uint32_t) { ++stats_; return true; }
bool __fastcall AvgRate(void*, void*, const char*, float, double) { ++stats_; return true; }
bool __fastcall Achieve(void*, void*, const char* name) { ++achievements; Say("the achievement", name); return true; }
bool __fastcall ClearIt(void*, void*, const char* name) { ++achievements; Say("the clearing of", name); return true; }
bool __fastcall Store(void*, void*) { ++stores; return true; }
bool __fastcall Progress(void*, void*, const char* name, uint32_t, uint32_t) { ++achievements; Say("the progress of", name); return true; }
}  // namespace

bool Install(void* stats)
{
    if (installed.load()) return true;
    if (failed.load()) return false;
    if (!stats)
    {
        HMODULE api = GetModuleHandleA("steam_api.dll");
        using Accessor = void*(__cdecl*)();
        const auto accessor = api ? reinterpret_cast<Accessor>(GetProcAddress(api, "SteamUserStats")) : nullptr;
        stats = accessor ? accessor() : nullptr;
        if (!stats) return false;                    // SteamAPI_Init has not run yet
    }
    void** table = *reinterpret_cast<void***>(stats);
    DWORD old = 0;
    if (!VirtualProtect(table, 14 * sizeof(void*), PAGE_READWRITE, &old))
    {
        failed = true;
        AIMP_ERR("stats guard: cannot unprotect the vtable of ISteamUserStats (%lu); this test game's achievements are NOT kept from Steam", GetLastError());
        return false;
    }
    table[3] = table[4] = reinterpret_cast<void*>(&SetStat);
    table[5] = reinterpret_cast<void*>(&AvgRate);
    table[7] = reinterpret_cast<void*>(&Achieve);
    table[8] = reinterpret_cast<void*>(&ClearIt);
    table[10] = reinterpret_cast<void*>(&Store);
    table[13] = reinterpret_cast<void*>(&Progress);
    VirtualProtect(table, 14 * sizeof(void*), old, &old);
    installed = true;
    AIMP_INFO("stats guard: installed on ISteamUserStats %p: achievements and statistics of this test game stay here", stats);
    return true;
}

std::string Json()
{
    char out[160];
    _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"installed\":%s,\"stats\":%u,\"achievements\":%u,\"stores\":%u}", installed.load() ? "true" : "false", stats_.load(), achievements.load(), stores.load());
    return out;
}
}  // namespace aimp::stats_guard