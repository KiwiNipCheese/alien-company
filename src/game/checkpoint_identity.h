#pragma once
#include "net/load_wire.h"
#include <cstddef>
#include <string>
#include <vector>
namespace aimp {
// The load cycle's checkpoint slot (game/checkpoint_slot.h; default 1 = CHSV01).
// The load channel pins it when it arms; every identity/image read below reads
// CHSV0<slot>.ais.
void CheckpointSessionSlotSet(unsigned slot);   // also resets the source to the slot file
unsigned CheckpointSessionSlotGet();
// The cycle's source when it is not the slot file (game/checkpoint_slot.h): a
// mission save read through Steam (steamName "MSSV04.ais"), or, on the twin
// testbed, a captured save on disk (diskPath, [twin] checkpoint_file). Identity
// and image reads then read that source; the native load still reads the slot
// file, and the load channel serves the source's bytes to that read through
// CheckpointTransferStage/ArmLoad exactly as a client's transferred image. A
// missing or non-TECH_COMMS source is refused as configured_checkpoint_missing
// / configured_checkpoint_not_tech_comms. Set after CheckpointSessionSlotSet.
void CheckpointSessionSourceSet(const std::string& steamName,const std::string& diskPath);
std::string CheckpointSessionSourceGet();       // the file name or path actually read
bool CheckpointSessionSourceSubstituted();
// Present/session thread. Reads the actual Steam account's checkpoint (the
// session slot) twice using the same RemoteStorage FileRead interface as the
// native loader; no save writes.
// While a transferred host checkpoint is staged (connected client), the
// checkpoint component is that image instead (never with retainForReplay).
const char* CheckpointIdentityRead(load_wire::Identity& identity,bool retainForReplay=false);
// Load-channel arming: as CheckpointIdentityRead, except that a readable
// account whose CHSV01 is absent or not the supported TECH_COMMS save returns
// "verified_without_checkpoint" with the verified build and a zero checkpoint
// digest, so a joining client can receive the host's checkpoint. RemoteStorage
// being unavailable stays the transient identity failure.
const char* CheckpointJoinIdentityRead(load_wire::Identity& identity);
// A carried level transition (net/load_channel.cpp): the identity of `level` itself, with no
// checkpoint. Executable and module as above, the level's installed COMMANDS.PAK mapped to its
// canonical digest (refused unless the manifest accepts it), and in place of the checkpoint digest
// SHA-256("AIMP level transition v1" NUL level-id NUL canonical). Refuses a non-session level.
const char* CheckpointTransitionIdentityRead(const level_manifest::Manifest& level,load_wire::Identity& identity);
// Connected client offered a checkpoint whose identity names another level's archive (the host's
// checkpoint is in another session level than this account's own save): this process's build
// identity for the registered level whose canonical COMMANDS.PAK digest is `canonical` (checkpoint
// digest zero). Refusals by name: host_level_not_registered, host_level_not_a_session_level,
// host_level_archive_unsupported_here (this installation's archive of that level is not one its
// generated manifest accepts), or a build failure. The active level is not changed here.
const char* CheckpointLevelIdentityRead(const load_wire::Digest& canonical,load_wire::Identity& identity);
// Host: the exact local CHSV01 bytes it serves (double read, header, SHA-256).
// Never perturbed by [debug] fake_checkpoint_mismatch. Never changes the active level: a save of
// another level than the active one is unsupported here (the host's world is the active level).
const char* CheckpointImageRead(std::vector<uint8_t>& bytes,load_wire::Digest& digest);
// Host keeping its world: its session checkpoint file, read only for the fresh image's second MiB
// (the other levels' state). Any registered CHSV layout of any level is accepted and the active
// level never changes: after a carried level transition the file still names the level left behind
// while the live world (the fresh image's first MiB) is the active level.
const char* CheckpointFileTailRead(std::vector<uint8_t>& bytes);
// Host keeping its world: `bytes` is the fresh image of its live world (the retail serializer names the
// live level at +32). Arming read the session checkpoint file and activated *its* level, which need not
// be the level the host is in (it played or switched into another level alone, or loaded a save of
// another level, before it opened the session). The live level becomes the active level here, with the
// verification a loading endpoint's own save passes: a registered session level whose installed archive
// its generated manifest accepts (retail executable). "verified" (also when it already was active) or a
// refusal by name (host_world_level_not_registered, host_world_level_not_a_session_level,
// host_world_level_archive_unsupported, host_world_level_activation_refused, ...); the active level is
// unchanged on a refusal. Only while no channel is armed (the host's Waiting phase).
const char* CheckpointServedLevelActivate(const uint8_t* bytes,unsigned count);
// This process's build identity for its active level (executable, module, canonical archive),
// without reading any save: checkpoint digest zero.
const char* CheckpointBuildIdentityRead(load_wire::Identity& identity);
bool CheckpointSha256(const uint8_t* bytes,size_t size,load_wire::Digest& digest);
// Connected client: the host's checkpoint received by the load channel, kept
// in memory only. Stage re-verifies SHA-256 and the header: the image's level must be the
// session level of the host's announced archive, installed here with an accepted archive; it then
// becomes the active level ("staged" or a refusal). Arm immediately precedes CheckpointLoadSlot(slot); the next
// exact native read of CHSV0<slot>.ais (AI.exe+654C66) then returns these
// bytes. LoadFinish
// requires that read at WorldReady and releases the bytes. Release revokes
// identity and native substitution after any failure or reset (including a
// dispatch that failed before the read).
const char* CheckpointTransferStage(const load_wire::Identity& host,std::vector<uint8_t> bytes);
bool CheckpointTransferArmLoad(uint32_t generation,uint32_t nextGeneration,unsigned slot);
bool CheckpointTransferLoadFinish(uint32_t generation);
void CheckpointTransferRelease(const char* reason);
std::string CheckpointTransferJson();
bool CheckpointReplayBindSource(uint32_t sourceStartMs,uint32_t generation);
bool CheckpointReplaySealSource(uint32_t sourceStartMs);
const char* CheckpointReplayIdentityRead(load_wire::Identity& identity);
bool CheckpointReplayLoadArm(uint32_t sourceStartMs,uint32_t generation,uint32_t nextGeneration);
void CheckpointReplayCancelBeforeDispatch();
void CheckpointReplayAbandonLoad();
bool CheckpointReplayLoadFinish(uint32_t sourceStartMs,uint32_t generation);
bool CheckpointReplayLoadReady(uint32_t sourceStartMs,uint32_t generation);
void CheckpointReplaySetReadHook(bool installed);
// Called after the sole Steam FileRead original; never suppresses FileWrite.
int CheckpointReplayReadResult(uintptr_t caller,const char* file,void* data,int capacity,int original);
std::string CheckpointReplayJson();
}
