#pragma once
#include <cstdint>
// Authored checkpoints on a connected client. Pure; tools/test_level_exit_policy.cpp.
//
// Every authored checkpoint (save terminals, scripted mission saves, the
// level-exit BeforeSwitchToAmbient) reaches the Checkpoint entity's message
// handler 1A2590 with message 0x57 once the world image is serialized. It
// fires on_captured, then decides at 1A26C0:
//   save path    (catalog ready, not a DLC level [78BC60 at 1A26E8], saves
//                 not disabled [+0xC54]): 3A90B0 save request (+0xAC0), then
//                 on_saved + finished_saving; finished_saving_to_hdd only when
//                 the write completed (message 0x58 from 3B2BB0)
//   no-save path the same on_saved + finished_saving, finished_saving_to_hdd
//                 after a short delay, no request, no write, no slot flip; for
//                 a manual save (type 1) a "saves disabled"/"iron man" dialog
//                 only when the catalog is not ready or +0xC54 is set
// Save_Terminal resumes its keycard animation on finished_saving either way.
// A client blocks every Steam Cloud write (game/save_guard.h), so the save
// path ran a real save that was then dropped as "successful": the save
// manager went busy, the CHSV slot flipped to a file never written, and the
// game believed it saved. Answering "DLC level" at exactly the 1A26E8 call
// makes the game take its own no-save path instead (no dialog: the catalog is
// ready). Every other 78BC60 caller is untouched.
namespace aimp::checkpoint_save_policy {

constexpr uintptr_t kIsDlcLevelRva=0x38BC60;
constexpr uintptr_t kCheckpointSaveDecisionCallRva=0x1A26E8;
constexpr uintptr_t kCheckpointSaveDecisionReturnRva=0x1A26ED;

// clientNoSave: this endpoint is a connected co-op client (its saves are host-only).
inline bool ForceNoSavePath(uintptr_t returnRva,bool clientNoSave){
    return clientNoSave&&returnRva==kCheckpointSaveDecisionReturnRva;
}

} // namespace aimp::checkpoint_save_policy
