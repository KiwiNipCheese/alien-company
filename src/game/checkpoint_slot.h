#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
// Which CHSV slot a load cycle uses (identity, host serve, coordinated load,
// client read substitution). Pure; tools/test_checkpoint_slot.cpp.
//
// The game keeps checkpoints as a current/previous pair. A CHSV save goes to
// the other slot than the current one (7A90B0: ACE==0 ? 1: 0); on success
// 7B2BB0 makes it current (+0xACE := slot, +0xAD2 := old current). At boot
// 7B2D50 sets +0xACE to the newest CHSV the storage catalog lists ("Continue").
// After the session's own CHSV01 load the host's first terminal save therefore
// lands in CHSV00, and a later death relaunch that reloaded CHSV01 would lose it.
//
// [net] checkpoint (or the older key checkpoint_slot) = auto (default) | 0 | 1 | MSSVnn:
//   auto    the save manager's current slot once its catalog is ready, else
//           CHSV01 after a bounded wait (the pre-2026-12 behaviour)
//   0|1     always that file (the twin testbed pins 1: twins never write saves)
//   MSSVnn the account's mission-start save nn (MSSV04 = Mission 4, M07's
//           start; MSSV16 = Mission 16, M30's). Its bytes reach the native
//           loader through the same CHSV01 slot load and FileRead substitution a
//           client's transferred checkpoint uses (game/transferred_checkpoint.h),
//           so host and client keep identical slot mechanics. A host refuses a
//           mission save that is missing or not TECH_COMMS (net/load_channel.cpp).
// The twin testbed may also serve a captured save file ([twin] checkpoint_file,
// core/twin.h) the same way: a "source" that is not the slot file itself.
namespace aimp::checkpoint_slot {

enum class Policy : uint8_t { Auto, Slot0, Slot1, Mission };

constexpr unsigned kMaxMission=99;   // "%s%02u" (013E91D0): MSSV00..MSSV99

// `mission` receives nn for MSSVnn (untouched otherwise).
inline bool Parse(const std::string& text,Policy& out,unsigned& mission){
    if(text.empty()||text=="auto"){out=Policy::Auto;return true;}
    if(text=="0"||text=="CHSV00"||text=="chsv00"){out=Policy::Slot0;return true;}
    if(text=="1"||text=="CHSV01"||text=="chsv01"){out=Policy::Slot1;return true;}
    // MSSVnn / mssvn, optionally with ".ais".
    std::string t=text;
    if(t.size()>4&&(t.compare(t.size()-4,4,".ais")==0||t.compare(t.size()-4,4,".AIS")==0))t.resize(t.size()-4);
    if(t.size()<5||t.size()>6)return false;
    for(size_t i=0;i<4;++i)if((t[i]|0x20)!="mssv"[i])return false;
    unsigned n=0;
    for(size_t i=4;i<t.size();++i){if(t[i]<'0'||t[i]>'9')return false;n=n*10+unsigned(t[i]-'0');}
    if(n>kMaxMission)return false;
    out=Policy::Mission;mission=n;return true;
}
inline bool Parse(const std::string& text,Policy& out){unsigned mission=0;return Parse(text,out,mission);}
inline const char* PolicyName(Policy p){return p==Policy::Slot0?"0":p==Policy::Slot1?"1":p==Policy::Mission?"mission_save":"auto";}
// "MSSV04.ais" (the native name format "%s%02u", prefix MSSV at 013E90C4).
inline std::string MissionFileName(unsigned mission){
    char name[16];std::snprintf(name,sizeof(name),"MSSV%02u.ais",mission>kMaxMission?kMaxMission:mission);return name;}

constexpr uint32_t kCatalogWaitMs=15000; // auto: how long arming waits for the native catalog

struct Choice {
    unsigned slot=1;
    bool ready=true;        // false: wait (do not arm yet)
    const char* why="legacy_chsv01";
};

// managerValid/catalogReady/currentSlot from CheckpointRead(); waitedMs since
// this process first tried to arm a load cycle.
inline Choice Choose(Policy policy,bool managerValid,bool catalogReady,int currentSlot,uint32_t waitedMs){
    Choice c;
    // A mission save always loads through the CHSV01 slot (its bytes are served
    // to that slot's native read, as a client's transferred checkpoint is).
    if(policy==Policy::Mission){c.slot=1;c.why="configured_mission_save";return c;}
    if(policy==Policy::Slot0){c.slot=0;c.why="configured_chsv00";return c;}
    if(policy==Policy::Slot1){c.slot=1;c.why="configured_chsv01";return c;}
    if(managerValid&&catalogReady&&(currentSlot==0||currentSlot==1)){
        c.slot=unsigned(currentSlot);c.why="native_current_slot";return c;}
    if(waitedMs<kCatalogWaitMs){c.ready=false;c.why="waiting_for_native_save_catalog";return c;}
    c.slot=1;c.why="native_slot_unknown_fell_back_to_chsv01";return c;
}

// "CHSV00.ais" / "CHSV01.ais" (format "%s%02u" at 013E91D0 plus ".ais").
inline const char* FileName(unsigned slot){return slot==0?"CHSV00.ais":"CHSV01.ais";}
inline bool IsSlotFile(const char* file,unsigned slot){return file&&!std::strcmp(file,FileName(slot));}

// The slots this game wrote itself since its player last asked for the title (`era`, own_load.cpp): both are then of one campaign, and the other one than the
// current is the earlier save (own_load.h OwnLoadOlderSlot).
inline std::atomic<uint32_t> era{1},written[2]{};
inline void Wrote(const char* file){for(unsigned i=0;i<2;++i)if(IsSlotFile(file,i))written[i]=era.load();}
inline int Older(int current){return (current==0||current==1)&&written[0].load()==era.load()&&written[1].load()==era.load()?current^1:-1;}

} // namespace aimp::checkpoint_slot
