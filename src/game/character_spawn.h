#pragma once
#include <cstdint>
#include <string>

namespace aimp {
enum class FullBodyAppearance;
enum class FullPlayerAppearance : uint8_t;

struct CharacterSpawnSnapshot {
    uint32_t requestedId=0,generation=0,playerId=0; uintptr_t body=0;
    bool verified=false,poisoned=false,profileValid=false; uint32_t profileKind=0; char templates[1024]{};
    // Last full THE_PLAYER appearance decision (request values, not readback).
    // Names are FullPlayerAppearanceName() spellings; empty before any attempt.
    char appearanceRequested[16]{},appearanceApplied[16]{},appearanceReason[40]{};
    bool appearanceFallback=false,appearanceRefused=false;
    uint32_t appearanceDisplay=0,appearanceSkeleton=0,appearanceAnimSet=0;
    // requested == "auto": this PC's TECH_COMMS archive class and the appearance
    // it resolved to (before the recipe/registry preflight). Empty otherwise.
    char appearanceAutoArchive[16]{},appearanceAutoChoice[16]{};
};
CharacterSpawnSnapshot CharacterSpawnGetSnapshot();
// Access violations inside the game's own code since the first copy of this process: nearly always an engine call of the mod that faulted and was cut
// short by its __except, which nobody notices otherwise (spectate.cpp FallSpin to 24). Told in the log once a frame, the first 20 one by one.
void EngineFaultsFrame();
std::string EngineFaultsJson();          // status.json "engineFaults"
// Atomic generation read only; unlike GetSnapshot this does not refresh lifecycle.
uint32_t CharacterSpawnGeneration();
bool CharacterSpawnRegistered(uintptr_t body,uint32_t id);   // the engine's character registry still names this body, or a body with this id
bool CharacterSpawnWithdraw();    // the last request never got a body and the partner is gone: true once the engine has forgotten it
void CharacterSpawnStartOver();   // only for FullPlayerCopyStartOver, once that body is out of the registry

// ---------------------------------------------------------------------------
// One extra NPC, created by the engine through its own request path.
//
// Level load was traced end to end in build 0.8.60: a CATHODE Character entity
// builds a 0xF0-byte plain-data request and hands it to the character manager
// as a network-style message. The manager allocates a record, waits until every
// peer (one, in single player) has acknowledged, and only then runs the body
// factory. Nothing in the request is a live pointer, so a recorded request can
// be edited and resubmitted through the same entry point. That is what this
// module does. It never copies a Character object and never touches the arena.
// ---------------------------------------------------------------------------

// Installs the RequestCreate hook that records genuine requests as templates.
// Validates the executable first; a mismatch leaves the game untouched.
void CharacterSpawnInstallHooks();

// Num6: ask the manager for one more body of the recorded template, a couple of
// metres in front of you. Refuses while the drag probe holds a character.
// Num9 passes true: captured PLAYER template, forced fresh pair/dropped handle,
// is_player=false and CUTSCENE NPC attributes. Retains player asset fields.
// Ctrl+Shift+9: opt-in full-body appearance; Taylor, Ellen, Samuels, then Ricardo.
// Fails closed if none is registered; Ctrl+9 retains the original FP test.
void CharacterSpawnRequest(bool playerAsNpc = false, bool fullBody = false, const char* capturedType = nullptr);
// Exact requested appearance, no silent Ricardo fallback. Current-level native
// template registration is still required; asset packaging is a separate step.
void CharacterSpawnFullBody(FullBodyAppearance appearance);
// Full THE_PLAYER construction, separate from the established CUTSCENE avatar.
// Experimental native ownership isolation. The appearance swaps only display
// template and reference skeleton; the player anim set/tree are always kept
// (the NPC asset triplet crashes THE_PLAYER acts, see full_player_appearance.h).
// Refuses without consuming native contexts if the appearance is unavailable.
void CharacterSpawnFullPlayerCopy(FullPlayerAppearance appearance);
// spawn-player-copy: the appearance configured as [spawn] remote_appearance.
void CharacterSpawnFullPlayerCopyConfigured();
// The partner's body of the last request is Taylor in the space suit (full_player_appearance.h FullPlayerSuited). Any thread.
bool CharacterSpawnCopySuited();
// Admitted receiver baseline: captured THE_PLAYER recipe with the configured
// [spawn] remote_appearance; falls back to the original FP recipe if that
// display template is not registered in this level.
// Sets verified native request position/yaw before consuming private contexts.
void CharacterSpawnFullPlayerCopyAt(const float root[3],float yaw);

// Num7: ask the manager to destroy the body created by the last Num6.
void CharacterSpawnDespawn();
bool CharacterSpawnTwinDestroy();   // twin only: the engine takes the last spawned body away and nobody here is told
void CharacterSpawnWalkToggle(); // Ctrl+Shift+8: bounded native directional request.
void CharacterSpawnDriveToggle(); // Ctrl+Shift+5: arrows drive the current clone.
void CharacterSpawnStanceToggle(); // Ctrl+Shift+4: native crouch/stand experiment.
void CharacterSpawnPoseToggle(); // Ctrl+Shift+3: local evaluated-bone loopback.
void CharacterSpawnSightToggle(); // Ctrl+Shift+2: native sight-point loopback.
void CharacterSpawnPeerPoseToggle(); // Ctrl+Shift+1: admitted peer's evaluated bones.
// Ctrl+7: 90-second opt-in player-classified attack selection for current clone.
void CharacterSpawnPlayerAttackToggle();

// Per-frame follow-up on the Present thread: checks the exact spawned body and
// requests a bounded native-registry marker report, never a heap sweep.
void CharacterSpawnPoll();

// Num8: bounded root-input experiment. Observe Character+70 writers for two
// seconds, then move +/-0.75m around a fixed world anchor for 15 seconds. Check
// survival before each next write; visual and collision movement unverified.
void CharacterSpawnPuppetToggle();
// Ctrl+8 / Ctrl+Num8: separate bounded native velocity-input experiment.
void CharacterSpawnPhysicsToggle();
void CharacterSpawnStrugglePulse(); // Ctrl+6, top row: single opt-in native mash pulse
void CharacterSpawnPuppetTick();
// Ctrl+0: bind the current fresh player-assets clone to exactly one real peer.
// Ctrl+Shift+0: local motion replay through the same bounded root-input policy.
// Both are opt-in horizontal prototypes; no input, physics or animation grafts.
void CharacterSpawnPeerToggle(bool localReplay);
uint64_t CharacterSpawnBoundPeer(); // render-only duplicate suppression

} // namespace aimp
