#pragma once
#include <string>

// Retail debug-checkpoint jump and checkpoint fire, for the twin testbed only
// (core/twin.cpp: twin-debug-checkpoint:<section>, twin-checkpoint:<name>,
// twin-debug-checkpoints). Never called by a player build's normal paths.
//
// The level controller [0174EF40] keeps two lists of entity handles
// (count +8, data +0xC), read from a CHSV01 twin dump by running the retail
// getters in the snapshot emulator:
//   +0x3C  the level's 21 Checkpoint entities, name getter 00922220
//          ("Entry", "M07 Inside Comms", "CP01_SHUTTLE_BAY", "Save_station"...)
//   +0x40  its 16 DebugCheckpoint entities, name getter 009223B0
//          ("M07Pt01_FromTechHub", "M30_Pt01_FromAnesidora", the M07 and M30
//          SHORTCUT_0x sections, "AMB01_From*")
// 009224C0(index) (the pause menu's jump_to_debug_checkpoint, 0080E9A0 ->
// 00809640) copies debug entry `index` to +0x54 and requests +0xA4 = 4 (or 1
// when 0051B330 says so; 0 for every TECH_COMMS entry); 00922330(name) does the
// same for a Checkpoint into +0x50 (the level start's AUTORUN/BENCHMARK pick).
// The controller update 00932040 (under the CRITICAL_SECTION at 0174EF48) then
// fires that entity's trigger (009315D0: method 0x59 through 00930640) once its
// state +0xB8 is 1. Both requests are taken under the same lock here, with
// TryEnter: "busy" is retryable.
namespace aimp::debug_checkpoint {

// "requested:<index>" style results are static strings; detail goes to the log.
const char* Jump(const char* section);   // a DebugCheckpoint by section name
const char* Fire(const char* name);      // a Checkpoint by name (first match)
const char* LogLists();                  // both lists into aimp.log
std::string StatusJson();                // last request, both list sizes

} // namespace aimp::debug_checkpoint
