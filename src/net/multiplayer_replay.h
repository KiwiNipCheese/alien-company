#pragma once
#include <cstdint>
#include <string>
namespace aimp {
// Commands reserve one bounded local operation. LocalTick admits it against
// Session's real network state and shared native-owner predicate before any
// recording or one-shot native player construction begins.
const char* MultiplayerRecordStart(bool spawnAuthoredAlien=false);
const char* MultiplayerRecordStop();
const char* MultiplayerReplayStart(bool faults=false);
const char* MultiplayerReplayLoadCheckpoint(bool releaseForRoomPlacement=false);
const char* MultiplayerReplayStop();
void MultiplayerReplayLocalTick(bool nativeOwnersIdle,bool networkActive);
struct MultiplayerReplayFailure {
    bool retained=false,recording=false;
    uint32_t atMs=0,process=0,generation=0,sourceStartMs=0;
    std::string reason,component;
};
struct MultiplayerReplaySnapshot {
    bool pending=false,recording=false,preparing=false,replaying=false,failed=false;
    bool playerFinished=false,npcFinished=false,restartRequired=false,cleaning=false;
    bool alienFinished=false,hidingFinished=false,hidingKillFinished=false;
    bool doorFinished=false,worldFinished=false;
    bool sourceAdmission=false;
    bool reloading=false,loadReady=false;
    bool roomPlacementReady=false;
    bool spawnAuthoredAlien=false,alienSpawnQueued=false,alienSpawnObserved=false;
    const char* alienSpawnState="not_requested";
    bool cleanupTimedOut=false;
    uint32_t process=0,generation=0,sourceGeneration=0,sourceStartMs=0,startedMs=0,elapsedMs=0;
    const char* state="idle";
    MultiplayerReplayFailure firstFailure;
};
MultiplayerReplaySnapshot MultiplayerReplayRead();
std::string MultiplayerReplayJson();
}
