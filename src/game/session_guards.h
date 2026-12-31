#pragma once
#include <cstdint>
#include <string>
#include "game/level_exit_policy.h"
// Native guards that keep ordinary play from ending a co-op session:
//   - level exits: request_next_level 39A650 refuses a CATHODE SwitchLevel
//     while connected (game/level_exit_policy.h); the session then concludes
//     without an automatic relaunch ([net] level_exit = end_session)
//   - client saves: an authored checkpoint on a connected client takes the
//     game's own no-save path instead of a dropped "successful" save
//     (game/checkpoint_save_policy.h)
// Both hooks run on the game thread; Session::Tick feeds the context.
namespace aimp {

struct SessionGuardsContext {
    bool connected=false;    // an admitted load cycle exists (nonces, not failed)
    bool clientNoSave=false; // this endpoint is a co-op client
    bool host=false;         // this endpoint is the load barrier's elected host
    level_exit::Policy levelExit=level_exit::Policy::EndSession;
    level_exit::Transition levelTransition=level_exit::Transition::End;
};

struct SessionGuardsSnapshot {
    bool levelExitInstalled=false,saveInstalled=false;
    bool connected=false,clientNoSave=false,host=false;
    level_exit::Policy levelExit=level_exit::Policy::EndSession;
    level_exit::Transition levelTransition=level_exit::Transition::End;
    uint32_t levelExitRefused=0,levelExitPassedConnected=0,menuQuitsConnected=0;
    // [net] level_transition = carry: host SwitchLevels held for a carried transition (the
    // refusal above counts only exits that end or are ignored), and the native switches the
    // transition itself requested (SessionGuardsSwitchLevel).
    uint32_t levelExitCarried=0,transitionSwitches=0; uint32_t exitsDropped=0,pictureErrors=0,exitsSame=0;
    const char* switchState="idle"; // idle|queued|requested|failed:<reason>
    char switchLevel[72]{};
    uint32_t clientSavesSkipped=0;
    uint64_t lastRefusedAtMs=0,lastSkippedAtMs=0;
    char lastLevel[72]{};
    uint32_t lastExit=0;            // the SwitchLevel archetype instance (hash) whose script asked for it; 0 unknown
    const char* lastCaller="none";
};

// Idempotent; signature-checked (retail AI.exe only). Called with the other
// game hooks (CloneRuntimeInstall).
void SessionGuardsInstall();
// Present thread, every Session::Tick.
void SessionGuardsUpdate(const SessionGuardsContext& context);
SessionGuardsSnapshot SessionGuardsRead();
void SessionGuardsNoteSameExit();       // a held exit that belongs to the change under way (levelExitCarried counts it, too)
std::string SessionGuardsJson();

// Twin testbed lever (twin-level-exit, core/twin.cpp; scenario level_exit): in
// the next frame trigger phase, do what CATHODE SwitchLevel.trigger does for
// `nativeName` (default "Production\TECH_Hub"; find 3A86C0, queue 37B320, request 39A650) through the
// hooked choke point, as a SwitchLevel caller. Refused unless the guard would
// refuse the switch (connected, level_exit != allow): a twin never really
// changes level.
const char* SessionGuardsLevelExitLever(const char* nativeName="Production\\TECH_Hub");
// Host: take the level exit the friend's player took (load_channel transitionRequests). `exit`: the SwitchLevel archetype
// instance the friend's game ran. This host's own lift, train or mission script takes that exit from its press on (beat_relay.h BeatRelayExit:
// most often it is on its way already, told by the friend's press), because the mission ends between the press and the level change. If
// it does not come to its end in time, or nothing of it is known, this host runs its own instance's script from the step that chooses the
// arrival (SetInteger_1: Global.SpawnPositionNumber, then SwitchLevel_1). The request is held like this host's own exit. If it asks for
// no level in time either, the level is requested by name (the default entrance). Returns "level_exit_queued" or a refusal.
const char* SessionGuardsTakeExit(const char* nativeName,uint32_t exit);
// The level the game's own level manager has loaded or is loading ("Production\\TECH_Hub"; as 38BC20 reads it). False: none, unreadable.
bool SessionGuardsWorldName(char (&name)[72]);
// A carried level transition's native switch (net/load_channel.cpp, at its Commit): in the next
// frame trigger phase, do exactly what CATHODE SwitchLevel.trigger does for `nativeName` (find
// 3A86C0, queue 37B320, request 39A650(1)), passed through the hook. Returns "switch_queued" or a
// refusal; the outcome is SessionGuardsRead().switchState ("requested" once 39A650 returned).
const char* SessionGuardsSwitchLevel(const char* nativeName);
// door_trace.cpp ProcessTriggers, frame passes only (game/trigger_phase.h).
void SessionGuardsTriggerPhase(uintptr_t base,void* manager,unsigned mode);

} // namespace aimp
