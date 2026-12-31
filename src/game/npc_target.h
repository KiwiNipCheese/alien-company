#pragma once
#include <cstdint>
namespace aimp {
struct NpcDuelSide {
    uint32_t id=0,body=0,record=0,selectedId=0,pendingId=0,starts=0,releases=0,visits=0;
    uint32_t originalAlert=0,currentAlert=0,alertCalls=0,alertRestores=0;
    uint32_t playerRejected=0,pairAccepted=0,getRejected=0,attackRejected=0,attackChecked=0;
    uint32_t memoryResetCalls=0,calmAlertCalls=0;
    bool finished=false,cleanupOk=false,aggressionReady=false;
};
struct NpcDuelSnapshot {
    bool available=false,active=false,attack=false,calmAvailable=false,calmRequested=false;
    const char* state="idle";const char* stopReason="none";uint32_t generation=0,remainingMs=0,stableMs=0;
    NpcDuelSide sides[2];
};
const char* NpcDuelQueue(uintptr_t actor,uint32_t actorId,uint32_t victimId,uintptr_t player,uint32_t generation);
const char* NpcDuelAttack();
const char* NpcDuelCalm();
void NpcDuelCancel();
NpcDuelSnapshot NpcDuelRead();
struct NpcTargetSnapshot {
    bool available=false,active=false,hostile=false,attack=false;
    const char* state="idle";
    uint32_t actor=0,victim=0,actorId=0,victimId=0,generation=0;
    uint32_t forcedRecord=0,selectedId=0,starts=0,releases=0,visits=0,remainingMs=0;
    uint32_t candidateHits=0,enemyHits=0;
    uint32_t originalAlert=0,currentAlert=0,alertCalls=0,alertRestores=0;
};
void NpcTargetInstall();
const char* NpcTargetQueue(uintptr_t actor,uint32_t actorId,uint32_t victimId,uint32_t generation,bool hostile=false,bool attack=false);
void NpcTargetCancel();
void NpcTargetVisit(uintptr_t executor,uint32_t argument);
NpcTargetSnapshot NpcTargetRead();
// Host test lever (twin attack scenario): for a bounded lease, an Android whose
// OWN native target selection (system+10 record) already names the exact player
// body (the native remote copy, or the host's own player) gets one native
// SetAlertness(2) call in its scheduler visit: the same escalation the authored
// NPC_SetAlertness_Androids nodes and the native damage reaction perform. No
// target, alliance, eligibility or health write; nothing is restored after.
struct NpcProvokeSnapshot {
    bool active=false;const char* state="idle";
    uint32_t generation=0,remote=0,remoteId=0,visits=0,matches=0,calls=0,count=0,remainingMs=0;
    uint32_t provoked[18]{};
};
const char* NpcProvokeRemoteQueue(uintptr_t player,uint32_t playerId,uint32_t generation,uint32_t seconds);
void NpcProvokeCancel();
NpcProvokeSnapshot NpcProvokeRead();
// Host test lever for the Alien (twin scenario alien_kill), the analogue of the
// Android provoke above: for a bounded lease, an Alien whose OWN target
// selection (system+10 record) names the exact player body and that stands
// within AlienProvokeRangeM of it gets its logic flag SHOULD_ATTACK (native
// index 10, body+4246) set through the native setter 385B10 in its own
// behaviour-tree visit: the write ALIEN_BEHAVE.XML's ActionSetLogicCharacterFlags
// performs, which enters its ATTACK_CORE_BRANCH. That branch attacks
// (ActionMeleeAttack) only if its melee selector admits an attack at once, else
// idles 0.5 s and clears the flag, so the flag is set only while the selector
// (body+34B4, "any" byte +D) reports one; one call per actor per second.
constexpr float AlienProvokeRangeM=4.0f;
// Grab mode (agent command alien-grab-remote): instead of the flag, within
// AlienGrabRangeM the same visit begins the native grab of the copy through
// NpcPairedNativeHostAlienGrab (npc_paired_native.h), at most once a second.
// The hunting Alien came within 3 m of the copy in ~1% of samples; the client's replica begin accepts 5 m.
constexpr float AlienGrabRangeM=4.0f;
// The grab lever waits while the Alien's current action (body+36C vtable) is
// one its own movement manager still runs a fixed sequence for: action18
// (EADB58, the authored/scripted animation action, here the vent exit beside
// the reception entry) and the backstage/vent families 75 (DBB2A0), 76
// (DBB360) and 77 (DBB1B8). A grab begun there is replaced natively within one
// frame and the Alien returns to its vent: two grabs begun 330 and 530 ms after a host
// action18 (vent exit 4.0 m from the copy) each ended unattached after 31 ms,
// the Alien went backstage for ~60 s and the 240 s window ran out. Every
// passing lever grab began outside action18.
constexpr bool AlienGrabLeverDefers(uint32_t actionVtableRva){
    return actionVtableRva==0xEADB58||actionVtableRva==0xDBB2A0||actionVtableRva==0xDBB360||actionVtableRva==0xDBB1B8;
}
struct NpcAlienProvokeSnapshot {
    bool active=false;const char* state="idle";
    uint32_t generation=0,remote=0,remoteId=0,visits=0,matches=0,inRange=0,calls=0,remainingMs=0,lastActor=0;
    float lastDistance=-1;
    // Melee availability as the Alien's own tree saw it at its last matching
    // visit (2EFB20 reads selector body+34B4 byte +8+type; 2D5C60 sets it from
    // entries whose flags at +20+i*10 carry bit 4 (2D5DC0: direction, stance,
    // target class) and bit 2; 2FBA40 clears all when the Alien +2DA is set or
    // only the target +2B4 is): bit t of `available` = byte +8+t.
    uint32_t available=0,entries=0,matchBits=0,clearBits=0,bothBits=0,inRangeAvailable=0;
    uint8_t alienBusy=0,alienLow=0,targetLow=0,targetSpecial=0,targetLocal=0;
    bool grab=false;uint32_t grabCalls=0,grabBegun=0;const char* grabResult="";
    // Visits in grab range that waited for AlienGrabLeverDefers, and the last such action's vtable RVA.
    uint32_t grabDeferred=0,grabDeferredAction=0;
};
const char* NpcAlienProvokeQueue(uintptr_t player,uint32_t playerId,uint32_t generation,uint32_t seconds,bool grab=false);
// Evidence only (read, never written): what the attack preconditions of a
// locally simulated Alien's own tree (ALIEN_ATTACK_PRECONDITION.XML) read at its
// behaviour-tree visits. Predicates: HasMotivation 2D3630 ([body+31EC]+1B+t),
// SenseActivationAbove 2D2D10 (level [body+3160+s*4]+14, trigger
// [body+3180+s*4]+14), HasTimerExpired 2D38B0 ([body+3214+t*4]+14 == 0),
// HaveTarget 2EFA70 ([body+3154]+10), HasValidRouteToTarget 2DDC00 (selected
// record +444 == 0), IsInVent 2EAE10 (+2B4); motivation permissions are the
// controller [body+3498]+C+(t-1) (323C90), logic flags body+423C+i (385B00).
struct NpcAlienDecisionSnapshot {
    uint32_t visits=0,actor=0,targetId=0,targetKind=0;   // targetKind 0 none, 1 local player, 2 other player body (the copy), 3 NPC
    uint32_t route=0xFFFFFFFF,routeQuery=0;float routeDistance=-1;
    // The record's navmesh path query (+420, 31CFD0 -> 4570D0): state +4 (1 done), result +C (1 path);
    // visits that saw one, and the last done result; the query's own end points (+400 target, +3F4 observer).
    uint32_t queryVisits=0,queryDone=0,queryResult=0xFFFFFFFF;float queryTarget[3]{},queryObserver[3]{};
    // Every completed path query a locally simulated Alien's target record consumes (record update
    // 3245A0, query +4 == 1): result +C (1 = path) counted per target kind (copy = other player body,
    // local = the local player); bucket 7 holds values >= 7. Last end point the query reports (+14).
    uint32_t routeResultCopy[8]{},routeResultLocal[8]{};float routeEnd[3]{};
    uint64_t motivations=0,permissions=0;                 // bit t, t = 1..35
    int32_t level[8]{};uint32_t triggered=0;              // senses 0..7
    uint32_t timers=0,flags=0,targetFlags=0;              // bit i
    uint8_t haveTarget=0,selfInVent=0,targetInVent=0,targetBusy=0,enemy=0;   // enemy: 37A790's faction bit (body+2E4, world+34 table)
    uint32_t localVisits=0,copyVisits=0,attackLocal=0,attackCopy=0,visualLocal=0,visualCopy=0,routeLocal=0,routeCopy=0;
};
NpcAlienDecisionSnapshot NpcAlienDecisionRead();
// Evidence (twin, host): the same two gates for every locally simulated NPC
// kind (profile kind 1 Alien, 2 Android, 3+ humans), to tell an Alien-only
// failure from a level-wide one. Per kind: behaviour-tree visits, visits with
// a VISUAL sense level object (body+3160, 2D2D10) and its highest level, and
// the finished target-route path query results (3245A0, result +C, 1 = path).
// Per sense s (sense object +64): calls of the sense update 329120 (thiscall, 9 args, RET 24),
// calls that returned nonzero, calls per mode (arg5: 0 stimulus, 1..4 others, 5 = above 4), the
// largest stimulus strength (arg2) and accumulated value (+5C) seen after the call, and the
// highest level message (slot 3+s, +14) after it (-2 none).
struct NpcSenseUpdateRow {uint32_t calls=0,ok=0,modes[6]{};float maxStrength=0,maxValue=0;int32_t maxLevel=-2;};
// Decision-visit gates of the same update for that kind: hidden/backstage bytes (37A300 body+2DA,
// IsBackstage 37A350 body+2DA||+2DB, +2DC), the sense limiter [body+34D4] (VISUAL +B4 && !+B5,
// all senses +C4, blocked until +98 against the clock or the frozen +A0 when it is not -1).
struct NpcSenseCensusRow {uint32_t visits=0,visualPresent=0,visualMax=0,route[8]{};
    uint32_t hidden=0,backstage=0,backstage2=0,visualLimited=0,allLimited=0,timeLimited=0,limiterBits=0;float limiterUntil=0,clock=0;
    // The sight raycasts (visibility manager [world+10], 32B1B0 -> 325330): visits whose body has an
    // observer context in its list (+48/+4C, context +8 = body), whose life byte +1122 > 1 or state
    // +32C == 3 skip it; the sensing set (+4274) and its view cone set (attributes [+1154] +280/+468/
    // +610/+7B8, table [world+14] + 20*i: +8 cone count, longest cone range); visits whose selected
    // target record has a visibility (+474) above zero (2E2900, the result of those raycasts).
    uint32_t registered=0,lifeBlocked=0,stateBlocked=0,sensingSet=0xFFFFFFFF,viewcone=0xFFFFFFFF,viewcones=0,recordVisible=0;float viewRange=-1;
    NpcSenseUpdateRow senses[8];};
struct NpcSenseCensus {NpcSenseCensusRow kinds[10];};
NpcSenseCensus NpcSenseCensusRead();
void NpcAlienProvokeCancel();
NpcAlienProvokeSnapshot NpcAlienProvokeRead();
// Host test lever (twin scenarios human_shoots_client, human_fire_presentation):
// no hostile armed human is reachable from CHSV01, so
// for a bounded lease every human (profile kind 3..9) this process simulates and
// whose pair matches `pair` (0:0 = any) is made hostile to the exact player
// body (the native copy of the client): its relation component (37A800/37A790)
// accepts that body as candidate and enemy, its target system gets the native
// forced target 32AFB0 (re-forced at most once a second if lost) and its alert
// owner the native SetAlertness(2), all in its own behaviour-tree visit. Its own
// tree then draws, aims and fires (3CCFB0) natively. Cancel clears only the
// forced record this lever installed.
struct NpcHumanHostileSnapshot {
    bool active=false;const char* state="idle";
    uint32_t generation=0,remote=0,remoteId=0,pairLeaf=0,pairParent=0,visits=0,matches=0,forces=0,alertCalls=0,relationHits=0,remainingMs=0;
    uint32_t actorId=0,actorBody=0,forcedRecord=0,selectedId=0,currentAlert=0,released=0;
};
const char* NpcHumanHostileQueue(uintptr_t player,uint32_t playerId,uint32_t generation,uint32_t seconds,uint32_t pairLeaf=0,uint32_t pairParent=0);
void NpcHumanHostileCancel();
NpcHumanHostileSnapshot NpcHumanHostileRead();
}
namespace aimp {
// Host test lever (twin scenarios joe_notice_client, human_notice_client): the
// authored NPC_SetAlertness (AGGRESSIVE 2) on named NPCs, with no target, no
// relation and no player involved: each queued id (an NPC of kind 2..9 this
// process simulates) gets one native SetAlertness(level) (320090) call in its
// own behaviour-tree visit. Whom it then fights is its own selection. Up to
// eight ids per lease; a pending id expires with the lease.
struct NpcAlertRow {uint32_t id=0,kind=0,level=0,before=0,after=0;bool applied=false;};
struct NpcAlertSnapshot {
    bool active=false;const char* state="idle";
    uint32_t generation=0,count=0,applied=0,remainingMs=0;
    NpcAlertRow rows[8];
};
const char* NpcAlertQueue(uint32_t id,uint32_t level,uint32_t generation,uint32_t seconds);
// Twin only, host (twin-ignored:<0|1>): from now on no NPC of this game takes either player for prey. The ini's *_ignore_* keep the Alien in its vents from the start.
const char* NpcIgnorePlayers(bool on);
const char* NpcIgnoreOne(bool host);       // twin-ignored:host|client: only that one, until the next twin-ignored
NpcAlertSnapshot NpcAlertRead();
}
