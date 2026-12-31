#pragma once
#include <cstdint>
// What the game's save manager ([world+0x78]) is doing, from its raw fields.
// Retail AI.exe dde66521..., preferred VAs.
//
// +0x820 state word, written only through 77B770(state). Its per-frame update
//   7C7A50 dispatches on it (jump table 7C7E68):
//     0         idle
//     1..6      storage/catalog enumeration (boot, device change)
//     0x10      checkpoint LOAD in flight: set only by 78C910, the load-by-name
//               entry every native load reaches (79AED0 slot, menu, death
//               reload, the mod's CheckpointLoadSlot); completion 7B2730
//     0x11      checkpoint WRITE in flight: 7C7A50 submits the descriptor at
//               +0x828 (CHSV00/01 or MSSVnn) to the storage worker; completion
//               7B2BB0 flips +0xACE/+0xAD2 and sends message 0x58
//     0x15/16   PROGRESSION write in flight (79AF70; 7B2BB0 chains 0x11 -> 0x15)
//     0x17      settings write in flight (79ACB0)
//     0x22      re-save after a mission-save (MSSV) load or write (7B2730/7B2BB0)
//     other     a modal save/load dialog (7..0xF, 0x14, 0x18..0x21; texts
//               AI_UI_DLG_WSETUP_CONFIRM_*, AI_UI_DLG_WCONFIRM_*)
// Request bytes, consumed by 7C7A50 only while the state is 0:
//   +0xAC0 checkpoint save requested (7A90B0; +0xAC1 = confirm-overwrite)
//   +0xAC8/+0xAC9 progression save requested (7A8DD0 / 7A8D30)
//   +0xACA settings save requested (79ACB0 re-arms it)
// +0x404C "load current/previous" requested while the catalog was not ready
//   (7A8F60, 7A9000, 772B10); 7C7A50 clears it and only shows a "cannot load"
//   dialog (77CB20): no world is ever replaced through it.
// 77B630 ("busy") = state != 0 || AC0 || AC8 || AC9 || ACA: saves AND loads.
// A save therefore looked exactly like a load to the old Playing guard.
namespace aimp::checkpoint_state {

constexpr uint32_t kLoad=0x10,kCheckpointWrite=0x11,kProgressionWrite=0x15,kProgressionWrite2=0x16,
    kSettingsWrite=0x17,kMissionResave=0x22;

enum class Activity : uint8_t { Idle, Load, Save, Storage, Dialog };

struct Raw {
    uint32_t state=0;
    uint8_t saveRequest=0,saveConfirm=0,progressionRequest=0,progressionStatsRequest=0,settingsRequest=0,refusedLoad=0;
};

inline bool LoadState(uint32_t state){return state==kLoad;}
inline bool WriteState(uint32_t state){
    return state==kCheckpointWrite||state==kProgressionWrite||state==kProgressionWrite2||state==kSettingsWrite||state==kMissionResave;}
inline bool StorageState(uint32_t state){return state>=1&&state<=6;}
inline bool SaveRequested(const Raw& r){return r.saveRequest||r.progressionRequest||r.progressionStatsRequest||r.settingsRequest;}
// Exactly the native 77B630 predicate.
inline bool Busy(const Raw& r){return r.state||r.saveRequest||r.progressionRequest||r.progressionStatsRequest||r.settingsRequest;}

inline Activity Classify(const Raw& r){
    if(LoadState(r.state))return Activity::Load;
    if(WriteState(r.state)||SaveRequested(r))return Activity::Save;
    if(StorageState(r.state))return Activity::Storage;
    if(r.state)return Activity::Dialog;
    return Activity::Idle;
}
// The world this process plays is about to be replaced natively.
inline bool LoadInFlight(const Raw& r){return LoadState(r.state);}

inline const char* Name(Activity a){
    switch(a){
    case Activity::Idle:return "idle";
    case Activity::Load:return "load";
    case Activity::Save:return "save";
    case Activity::Storage:return "storage";
    default:return "dialog";
    }
}

// Counts native saves seen by an observer that samples Classify() (Present
// rate): one per Idle/other -> Save edge, so a save that stays in flight for
// many frames counts once.
struct SaveCounter {
    Activity last=Activity::Idle;
    uint32_t saves=0,loads=0;
    void Observe(Activity now){
        if(now==Activity::Save&&last!=Activity::Save)++saves;
        if(now==Activity::Load&&last!=Activity::Load)++loads;
        last=now;
    }
};

} // namespace aimp::checkpoint_state
