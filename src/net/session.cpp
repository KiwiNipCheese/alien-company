#include "net/session.h"
#include "core/frame_cost.h"
#include "net/level_transition_native.h"
#include "game/own_profile.h"
#include "game/checkpoint_control.h"
#include "game/second_alien.h"
#include "game/npc_hearing.h"
#include "game/own_acts.h"
#include "game/director_exposure.h"
#include "game/npc_voice.h"
#include "game/npc_tension.h"
#include "game/npc_native_action.h"
#include "game/story_triggers.h"
#include "game/lift_rides.h"
#include "game/scene_relay.h"
#include "game/beat_relay.h"
#include "game/loading_screen.h"
#include "game/movie_relay.h"
#include "net/load_wait.h"
#include "net/alive_beat.h"
#include "net/share_channel.h"
#include "net/ping.h"
#include "game/player_keys.h"
#include "game/partner_leftovers.h"
#include "net/arrival_cover.h"
#include "game/rewire_relay.h"
#include "game/container_doors.h"
#include "game/ending.h"
#include "game/own_death.h"
#include "game/device_screens.h"
#include "game/container_doors.h"
#include "game/vent_ambush.h"
#include "game/device_in_use.h"
#include "game/give_item.h"
#include "game/shared_recordings.h"
#include "game/spectate.h"
#include "game/objective_mirror.h"
#include "game/world_activity.h"
#include "game/npc_attack_pacing.h"
#include "game/nearer_player.h"
#include "net/session_timeouts.h"
#include "net/frame_window.h"
#include "net/admission_skew.h"
#include "net/pause_channel.h"
#include "net/pause_sync.h"

#include "core/config.h"
#include "core/console.h"
#include "core/crash_record.h"
#include "core/log.h"
#include "core/relaunch.h"
#include "core/twin.h"
#include "game/game_state.h"
#include "net/steam_lobby.h"
#include "net/role_policy.h"
#include "net/transport.h"
#include "net/udp_link.h"
#include "game/save_guard.h"
#include "game/level_warm.h"
#include "game/player_swap.h"
#include "game/own_load.h"
#include "game/join_arrival.h"
#include "game/full_player_torch.h"
#include "game/full_player_traversal.h"
#include "game/pause_native.h"
#include "game/player_swap_policy.h"
#include "game/session_guards.h"
#include "net/avatar_channel.h"
#include "net/door_channel.h"
#include "net/npc_position_channel.h"
#include "net/player_channel.h"
#include "net/pickup_channel.h"
#include "net/alien_channel.h"
#include "net/feature_recovery.h"
#include "net/hiding_channel.h"
#include "net/hiding_kill_channel.h"
#include "game/player_hiding_kill_native.h"
#include "net/tool_channel.h"
#include "net/access_channel.h"
#include "net/native_event_channel.h"
#include "net/multiplayer_replay.h"
#include "net/world_channel_replay.h"
#include "net/load_channel.h"
#include "game/full_player_copy.h"
#include "game/full_player_death.h"
#include "game/npc_replica_native.h"
#include "game/npc_lifecycle_native.h"
#include "game/npc_replica_ai.h"
#include "game/npc_bootstrap_diagnostics.h"
#include "game/npc_paired_native.h"
#include "game/npc_pose_native.h"
#include "game/copy_drive.h"
#include "game/native_health_sync.h"
#include "game/door_trace.h"
#include "game/pickup_native.h"
#include "game/tool_native.h"
#include "game/alien_replica_native.h"
#include "game/alien_perception.h"
#include "game/player_hiding_native.h"
#include "game/full_player_thrown.h"
#include "game/full_player_explosion.h"
#include "game/character_spawn.h"
#include "game/clone_walk.h"
#include "game/clone_pose.h"
#include "game/clone_sight.h"
#include "game/authored_alien.h"
#include "game/player_teleport.h"
#include "game/npc_live.h"
#include "game/npc_target.h"
#include "game/gamepad_demo.h"
#include "game/agent_control.h"
#include "game/test_lease.h"

#include <windows.h>
#include <cstring>
#include <string>
#include <cmath>
#include <algorithm>
#include <sstream>
#include <cstdio>
#include <glm/glm.hpp>

namespace aimp {
namespace {

LARGE_INTEGER g_freq{};
LARGE_INTEGER g_start{};

// This process's monotonic microseconds (the link probe's clock).
uint64_t MonotonicUs() { return static_cast<uint64_t>(NowSeconds() * 1e6); }

// Names the player failure that closes admission instead of a generic native
// failure. Persistent storage: load/admission state keep this pointer. Written
// once, only before the first FailGameplayAdmission of an armed bootstrap.
const char* PlayerFailureReason(const PlayerChannelAdmissionSnapshot& player)
{
    static char reason[160];
    const auto native = FullPlayerRemoteGetSnapshot();
    const auto equipment = FullPlayerEquipmentRead();
    const char* detail = native.restartRequired && native.reason[0] ? native.reason :
                         equipment.failed && equipment.reason[0] ? equipment.reason : "player_health_failed";
    std::snprintf(reason, sizeof(reason), "player_failed:%s:%s", player.state ? player.state : "unknown", detail);
    return reason;
}

void FillHeader(MsgHeader& h, MsgType type)
{
    h.magic    = kProtocolMagic;
    h.version  = kProtocolVersion;
    h.type     = static_cast<uint8_t>(type);
    h.reserved = 0;
}

LobbyType ParseLobbyType(const std::string& s)
{
    if (s == "private")   return LobbyType::Private;
    if (s == "public")    return LobbyType::Public;
    if (s == "invisible") return LobbyType::Invisible;
    return LobbyType::FriendsOnly;
}

// [net] transport = udp: the peer is named by udp_peer ("ip:port") and has a
// synthetic ID (net/udp_link.h). Publishing that ID as peer_steamid lets the
// explicit-peer path -- AddPeer, avatar admission, client authority -- and
// every other peerSteamId consumer work unchanged.
void DeriveUdpPeer(Config& cfg)
{
    if (cfg.peerSteamId)
    {
        if (!UdpIsPeerId(cfg.peerSteamId))
            AIMP_WARN("transport=udp but peer_steamid %llu is a Steam identity, not a UDP endpoint; "
                      "set peer_steamid = 0 so udp_peer names the peer",
                      static_cast<unsigned long long>(cfg.peerSteamId));
        return;
    }
    if (cfg.udpPeer.empty())
    {
        if (cfg.mode == "client")
            AIMP_ERR("transport=udp client has no [net] udp_peer -- the host cannot be reached");
        else
            AIMP_INFO("transport=udp without udp_peer: peers are learned from their hello");
        return;
    }
    const uint64_t peer = UdpPeerIdFromEndpoint(cfg.udpPeer.c_str());
    if (!peer)
    {
        AIMP_ERR("transport=udp: udp_peer '%s' is not ip:port", cfg.udpPeer.c_str());
        return;
    }
    cfg.peerSteamId = peer;
    AIMP_INFO("transport=udp: peer_steamid = %llu, derived from udp_peer %s",
              static_cast<unsigned long long>(peer), cfg.udpPeer.c_str());
}

// Twin testbed only: [debug] admission_ready_delay_ms / _stage (net/admission_skew.h).
// Configured from the INI only while the twin runtime (AIMP_TWIN) is active;
// otherwise the stage stays Off and every admission_skew::Gate is a no-op.
void ConfigureAdmissionSkew(){
    const auto& cfg=Config::Get();const bool twin=twin::Active()&&cfg.debugAdmissionReadyDelayMs>0;
    const auto stage=twin?admission_skew::ParseStage(cfg.debugAdmissionReadyDelayStage.c_str()):admission_skew::Stage::Off;
    admission_skew::Configure(stage,twin?uint32_t(cfg.debugAdmissionReadyDelayMs):0);
    admission_skew::ConfigureFaults(twin::Active()?uint32_t(cfg.debugHidingBaselineRefusals):0);
    DoorChannelTwinRefusals(twin::Active()?unsigned(cfg.debugDoorRequestRefusals):0);
    ToolChannelConfigure(cfg.toolRefusalRecover,twin::Active()?unsigned(cfg.debugToolRefusals):0);
    PickupChannelConfigure(cfg.pickupAtOnce);NpcReplicaNativeAdaptiveDelay(cfg.adaptiveDelay);
    static uint64_t loggedKey=0;static bool armed=false,released=false;const auto& s=admission_skew::Current();
    if(!s.hold.armed)return;
    if(!armed||s.hold.key!=loggedKey){armed=true;released=false;loggedKey=s.hold.key;
        AIMP_WARN("twin admission skew: holding this endpoint at the %s stage for %u ms (debug admission_ready_delay_ms)",
            admission_skew::StageName(s.stage),s.delayMs);}
    if(s.hold.released&&!released){released=true;
        AIMP_WARN("twin admission skew: released the %s stage after %u ms",admission_skew::StageName(s.stage),s.hold.releasedAt-s.hold.since);}
}

// The first native owner of the old session that is not done ("" when all are): a suspended host says it (load_channel.cpp).
const char* NativeOwnersBusy(bool gameplayReady,bool sourceAdmission=false,bool replayLoad=false)
{
    const auto native=FullPlayerRemoteGetSnapshot();const auto np=NpcReplicaNativeRead();
    const auto teleport=PlayerTeleportRead();
    if(native.active)return "partner_copy_active";
    if(CharacterSpawnGetSnapshot().requestedId){const char* copy=FullPlayerCopyRetireBlocker();return *copy?copy:"partner_copy_body";}
    if(np.bound||np.activeOwners||np.ownedRequests)return "npc_replicas";
    if(NpcPairedNativeBusy())return "npc_grab";
    if(!NpcLifecycleNativeQuiescent())return "npc_lifecycle";
    if(!NpcReplicaBootstrapScriptsIdle())return "npc_scripts";
    if(NpcReplicaGateRead().actors&&!(replayLoad&&NpcPositionReplayBootstrapIdle()))return "npc_gates";
    if(CloneWalkBusy()||NpcStepRead().active||TestLeaseActive()||AgentControlHealthHoldActive()||ClonePoseActive()||CloneSightActive()||
       NpcIdleRead().active||NpcLiveRead().active||NpcTargetRead().active||NpcDuelRead().active||GamepadDemoBusy())return "test_lever";
    if(AuthoredAlienBusy())return "authored_alien";
    if(teleport.state==PlayerTeleportState::Queued||teleport.state==PlayerTeleportState::Verifying)return "player_teleport";
    if(!PickupChannelRetireReady())return "pickups";
    if(!ToolChannelRetireReady())return "tools";
    if(!HidingKillChannelRetireReady())return "hiding_kill";
    if(!HidingChannelRetireReady())return "hiding";
    if(!FullPlayerThrownRetireReady())return "thrown_items";
    if(!FullPlayerExplosionRetireReady())return "explosions";
    if(DoorChannelReplayRead().recording||DoorChannelReplayRead().prepared||WorldChannelReplayRead().recording||WorldChannelReplayRead().prepared)return "replay";
    if(!(AlienChannelRetireReady()||(sourceAdmission&&AlienChannelRecordAdmissionActive()&&AlienChannelRecordAdmissionIdle()))||!AlienPerceptionQuiescent())return "alien";
    if(!((gameplayReady||DoorCancelPending())&&DoorNativeReferencesIdle()))return "doors";
    return "";
}
// Only what hangs on the partner's copy and on the link between the players (net/local_swap.h): the NPCs, the doors and the story stay.
const char* PlayerOwnersBusy()
{
    const auto native=FullPlayerRemoteGetSnapshot();
    if(native.active||native.restartRequired||CharacterSpawnGetSnapshot().requestedId){const char* copy=FullPlayerCopyRetireBlocker();return *copy?copy:"partner_copy";}
    if(NpcPairedNativeBusy())return "npc_grab";
    if(!PickupChannelRetireReady())return "pickups";
    if(!ToolChannelRetireReady())return "tools";
    if(!HidingKillChannelRetireReady())return "hiding_kill";
    if(!HidingChannelRetireReady())return "hiding";
    if(!FullPlayerThrownRetireReady())return "thrown_items";
    if(!FullPlayerExplosionRetireReady())return "explosions";
    if(!AlienChannelRetireReady()||!AlienPerceptionQuiescent())return "alien";
    if(!FullPlayerTorchRetired()||!FullPlayerTraversalRetired())return "private_objects";
    if(!FullPlayerCopyNone()||!FullPlayerCopyAllowed(CharacterSpawnGeneration())||!FullPlayerEquipmentReuseReady())return "copy_receipt";
    return "";
}
bool NativeOwnersIdle(bool gameplayReady,bool sourceAdmission=false,bool replayLoad=false){return !*NativeOwnersBusy(gameplayReady,sourceAdmission,replayLoad);}

} // namespace

bool TwinDrainHolds(const LoadChannelSnapshot& load);

double NowSeconds()
{
    if (g_freq.QuadPart == 0)
    {
        QueryPerformanceFrequency(&g_freq);
        QueryPerformanceCounter(&g_start);
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart - g_start.QuadPart) / static_cast<double>(g_freq.QuadPart);
}

Session& Session::Get()
{
    static Session s;
    return s;
}
bool Session::BeginGameplayBootstrap(uint64_t host,uint64_t hostNonce,uint64_t clientNonce,uint32_t sequence,uint32_t expectedGeneration){
    const gameplay_admission::Key key{host,hostNonce,clientNonce,sequence,expectedGeneration};
    const auto self=SteamTransport::Get().SelfSteamId();
    if(!key.Valid()||!self||!m_netEnabled||!Config::Get().multiplayerAlpha||m_avatarPeers.size()!=1||
       !m_avatarPeers[0]||(host!=self&&host!=m_avatarPeers[0]))return false;
    if(m_bootstrapArmed&&!m_bootstrapFailed)return m_bootstrapKey==key;
    if(m_bootstrapArmed)ResetGameplayAdmission();   // the last attempt's: it is over
    if(!FullPlayerCopyInstall())return false;
    const NpcReplicaBootstrapKey npc{host,hostNonce,clientNonce,sequence,expectedGeneration,host!=self};
    m_npcOut=false;
    if(!NpcReplicaBootstrapBegin(npc)){
        // Rests of the last friend's NPCs: put away once more. If that does not help either, this admission goes without the NPCs.
        PartnerForget("the NPCs of the last session are not free",false);
        if(!NpcReplicaBootstrapBegin(npc)){m_npcOut=true;LeaveOut(feature_recovery::Feature::Npc,"npc_bootstrap_refused");}
    }
    if(host!=self&&!NativePlayerHealthBootstrapBegin(host,hostNonce,clientNonce,sequence,expectedGeneration)){
        NpcReplicaBootstrapReset();return false;
    }
    if(!AlienChannelPrime(host,self,expectedGeneration))LeaveOut(feature_recovery::Feature::Alien,"alien_prime_refused");
    m_bootstrapKey=key;m_bootstrapPeer=m_avatarPeers[0];m_bootstrapArmed=true;m_bootstrapFailed=false;
    m_ingressReady=m_gameplayReady=m_nativeReady=m_peerReady=m_commitSent=m_commitReceived=m_ackReceived=m_activeReceived=m_nativeCommitted=false;
    m_bootstrapStarted=GetTickCount();m_bootstrapWorldAt=m_nextBootstrapSend=0;m_bootstrapSaid=0;m_bootstrapState="primed_before_native_load";
    DoorChannelBootstrapBegin(expectedGeneration,host!=self);
    FullPlayerBootstrapInputBegin(expectedGeneration);
    return true;
}
void Session::ResetGameplayAdmission(){
    FeatureRecoveryReset();m_bootstrapFaultSeen=false;m_npcOut=false;m_npcHeldSince=0;m_blocking="";m_blockingSince=0;m_blockingTold=false;
    DoorChannelBootstrapClear();NativeEventChannelReset();
    HidingKillChannelReset();HidingChannelReset();ToolChannelReset();AccessChannelReset();PickupChannelReset();AlienChannelReset();
    // Strip provisional tokens before ordinary NPC cleanup can demote owners.
    NpcReplicaBootstrapReset();NativePlayerHealthBootstrapClear();FullPlayerBootstrapInputClear();
    FullPlayerRemoteSetGameplayReady(false);
    m_ingressReady=m_gameplayReady=m_bootstrapArmed=m_bootstrapFailed=m_nativeReady=false;
    m_peerReady=m_commitSent=m_commitReceived=m_ackReceived=m_activeReceived=m_nativeCommitted=false;
    m_bootstrapKey={};m_bootstrapPeer=0;m_bootstrapStarted=m_bootstrapWorldAt=m_nextBootstrapSend=0;m_bootstrapState="idle";m_worldSettleSince=0;
    m_round={};m_relink=m_roundOut=false;m_relinkAt=0;FullPlayerCopyNpcsStay(false);
}
namespace {bool exitAtOnce=false;}
const char* SessionTwinExitAtOnce(){exitAtOnce=true;return "exit_at_once";}
void Session::TickSessionGuards(){
    const Config& cfg=Config::Get();const auto load=LoadChannelRead();
    const uint64_t self=SteamTransport::Get().SelfSteamId();
    SessionGuardsContext c;
    // Connected: an admitted load cycle (both nonces) that has not failed. A
    // level exit before that changes nothing the session depends on.
    // A client waiting for the host's image of the next level ([net] level_transition = image) has no
    // nonces until that barrier opens, yet its own exits stay held: the host decides where both go.
    // Not while a host only puts away what its friend left behind: held then, its player could not leave the level, and the next level is
    // what clears a copy that does not go by itself (the exits stayed held for good).
    c.connected=cfg.multiplayerAlpha&&load.enabled&&!load.suspended&&((load.hostNonce&&load.clientNonce)||load.transitionImageWait)&&!load.restartRequired;
    // The same client test that blocks this process's Cloud writes (Start),
    // refined by the load barrier's elected host once it is known.
    const bool clientRole=load.host?(self&&load.host!=self):(cfg.mode=="client"||m_connectLobby!=0);
    c.clientNoSave=cfg.multiplayerAlpha&&m_started&&clientRole;
    c.host=cfg.multiplayerAlpha&&load.host&&self&&load.host==self;
    if(!level_exit::Parse(cfg.levelExit,c.levelExit))c.levelExit=level_exit::Policy::EndSession;
    if(!level_exit::ParseTransition(cfg.levelTransition,c.levelTransition))c.levelTransition=level_exit::Transition::End;
    SessionGuardsUpdate(c);
    TickPlayerSwap(c.host);
    SecondAlienSession(c.clientNoSave,m_gameplayReady&&!load.suspended,c.host,load.transitioning);
    SpectateHosting(c.host);
    TickFriendOut(cfg.multiplayerAlpha&&m_started&&clientRole);
    {   // The campaign is over: each player sees the credits to their end and goes to its own main menu from there. The friend's game is out of co-op from the credits on:
        // up to 0.10.37 it wanted back into the host's game as soon as that one had left them, "Joining your friend..." across its own credits.
        static uint32_t since=0;static bool left=false;const auto now=GetTickCount();
        if(!cfg.endingTogether||!EndingCredits()){since=0;left=false;}else if(!since)since=now|1;
        else if(clientRole&&!left&&uint32_t(now-since)>3000){left=true;if(LoadChannelLeave(kLeftByHand))AIMP_INFO("session: the campaign is over; this friend's game is on its own from the credits on");}}
    OwnLoadPolicy((cfg.multiplayerAlpha&&LoadChannelHoldsOwnLoad())||m_out.HoldsLoads());
    OwnLoadTitlePolicy(cfg.multiplayerAlpha&&!FullPlayerCopyNone());
    // A host that began with a mission save has its own saves blocked, and the files on its disk are its campaign's. Its last save is then this
    // session's own, kept in memory (save_guard::SessionRead); without that it would not be for both.
    m_playedTogether|=m_gameplayReady;
    const bool keepsGame=cfg.multiplayerAlpha&&cfg.joinImage!="file"&&m_playedTogether&&HostsThisGame();
    SpectateGameOverTick(cfg.multiplayerAlpha&&cfg.hostDeathRejoin&&cfg.joinImage!="file"&&c.host&&m_gameplayReady&&load.gameplayReady&&(!load.sourceServed||save_guard::SessionKept())&&!load.restartRequired,
        keepsGame&&cfg.hostDeathRejoin&&!m_gameplayReady,keepsGame,c.clientNoSave);
    if(OwnLoadHeld()&&!m_out.Left()){
        const auto cycle=LoadChannelRead();
        if(!cycle.suspended&&!cycle.transitioning&&LoadChannelHoldsOwnLoad()){
            // A game over (this mod's, or the level's own): the partner stays in its game and waits. Any other load, and one whose
            // cycle cannot open: the partner's copy goes and its game joins again.
            const char* why="";
            if(OwnLoadTitle())LoadChannelAbort("host_goes_to_the_title");
            else if(cfg.hostDeathRejoin&&(SpectateGameOverActive()||OwnLoadGameOver())){
                if(!LoadChannelReloadBegin(&why)){AIMP_WARN("session: the last save has no cycle of its own (%s); the partner joins again",why);LoadChannelAbort("host_loads_its_last_save");}
            }else LoadChannelAbort("host_loads_its_own_save");
        }
    }
    OwnLoadPhaseLate();
    if(OwnLoadHeld()){
        // Out of the credits the title is asked for in a world they hold (campaign_end: the copy could not go, and the released request
        // found no script pass to run in: a black screen for good).
        if(OwnLoadTitle()&&PauseNativeCreditsLetGo(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))))AIMP_INFO("own load: the credits let go of the world until the copy is gone");
        // A save is loaded from the pause menu, and behind it the world stands still: the copy's objects let go only in a running
        // one. The game leaves that menu for the load anyway.
        static uint32_t closed=0;const auto now=GetTickCount();
        if(PauseNativeRead().menuOpen&&uint32_t(now-closed)>1000&&PauseNativeQueue(PauseNativeOp::Close)){closed=now;AIMP_INFO("own load: the pause menu closes, the world runs until the copy is gone");}
    }
    // A refused level exit ends co-op on purpose: Conclude tells the partner,
    // and neither endpoint relaunches (core/relaunch_model.h Concluded).
    const auto guards=SessionGuardsRead();
    if(guards.levelExitRefused!=m_levelExitsSeen){
        m_levelExitsSeen=guards.levelExitRefused;
        // carry/image: a client's own exit is only refused (the host decides where both go), and so is
        // any exit while a transition the host announced is under way.
        // The client's game has already locked its player and faded to black: the host takes that exit for both.
        if(c.levelTransition!=level_exit::Transition::End&&!c.host&&c.connected&&!load.transitioning&&!load.transitionImageWait)
            LoadChannelTransitionRequest(guards.lastLevel,guards.lastExit);
        if(c.levelTransition==level_exit::Transition::End&&!load.transitioning&&!load.transitionImageWait&&
           level_exit::EndsSession(c.levelExit)&&c.connected&&LoadChannelConclude("level_exit_reached"))
            AIMP_WARN("session: level exit to '%s' while connected; co-op ends here (mission complete)",guards.lastLevel);
    }
    if(load.transitionRequests!=m_exitRequestsSeen){
        m_exitRequestsSeen=load.transitionRequests;
        if(c.host)AIMP_WARN("session: the friend's level exit to '%s': %s",load.transitionRequestLevel,
            SessionGuardsTakeExit(load.transitionRequestLevel,load.transitionRequestExit));
    }
    // carry: the host's held exit becomes a transition both players make together. One the
    // session cannot carry (not Playing, a destination that is no session level here) ends the
    // session as before.
    if(guards.levelExitCarried!=m_levelExitsCarriedSeen){
        m_levelExitsCarriedSeen=guards.levelExitCarried;
        const char* why="";
        // Read again: the own load above may have begun a change in this very tick. With the state from before it this exit was a second change, both
        // ways refused it, co-op was concluded and a native switch was queued beside the held load.
        const auto load=LoadChannelRead();
        // Both scripts take the exit: the friend's opened the change, this host's own comes to its end a moment later. One change, one exit.
        const bool same=load.changing||load.transitioning;
        if(same){SessionGuardsNoteSameExit();AIMP_INFO("session: this host's own exit to '%s' belongs to the change under way; nothing more to do",guards.lastLevel);}
        // Held once, the exit is this mod's to take: the level's script does not ask again, and its player stands in the dark.
        const bool carried=same||c.connected&&(LoadChannelTransitionBegin(guards.lastLevel,&why,c.levelTransition==level_exit::Transition::Image,c.levelTransition==level_exit::Transition::State)||
            LoadChannelTransitionAlone(guards.lastLevel));
        if(!carried&&!load.transitioning&&!load.changing){
            if(c.connected&&level_exit::EndsSession(c.levelExit)&&LoadChannelConclude("level_exit_reached"))
                AIMP_WARN("session: level exit to '%s' while connected cannot be carried (%s); co-op ends here",guards.lastLevel,why);
            // [net] level_exit other than end_session: co-op goes on, so its copy would never go.
            if(c.connected&&!level_exit::EndsSession(c.levelExit))
                AIMP_WARN("session: the held exit to '%s' is taken by this game alone: %s",guards.lastLevel,SessionGuardsSwitchLevel(guards.lastLevel));
            else if(!m_exitAlone.active&&m_exitAlone.Begin(guards.lastLevel,CharacterSpawnGeneration(),GetTickCount()))
                AIMP_WARN("session: this game takes the held exit to '%s' alone, once the partner's copy is gone",guards.lastLevel);
            return;            // from the next tick on: the copy's way out begins with the end of the session
        }
    }
    const uint32_t waited=GetTickCount()-m_exitAlone.since;using Do=exit_alone::Pending::Do;
    // Gone is what a carried change waits for (load_channel.cpp DrainTick): every owner idle, and the copy's own receipt through. Its body goes a frame or two
    // after the first (the switch was queued 5 ms before it).
    switch(const auto next=m_exitAlone.Step(m_exitAlone.active&&(exitAtOnce||(NativeOwnersIdle(m_ingressReady)&&!*PlayerOwnersBusy())),CharacterSpawnGeneration(),GetTickCount(),session_timeouts::kLevelTransitionDrainMs)){
    case Do::Go:case Do::GoLate:
        AIMP_WARN("session: the held exit to '%s' is taken by this game alone after %u ms%s: %s",m_exitAlone.level,waited,
            next==Do::GoLate?" (the partner's copy is still there)":"",SessionGuardsSwitchLevel(m_exitAlone.level));break;
    case Do::Forget:AIMP_WARN("session: the held exit to '%s' is forgotten: this game is in another world",m_exitAlone.level);break;
    default:break;
    }
}
// The friend goes to the main menu by its own hand, or the campaign has ended there: out of co-op, and an ordinary game again (net/friend_out.h).
void Session::TickFriendOut(bool friendHere){
    if(m_gameplayReady&&!m_wasReady)FeatureRecoveryPeerIsIn();
    m_wasReady=m_gameplayReady;
    const auto quits=OwnLoadMenuQuits();const bool asked=quits!=m_menuQuitsSeen;m_menuQuitsSeen=quits;
    if(!friendHere&&!m_out.Left())return;
    friend_out::View v;v.held=OwnLoadHeld()&&OwnLoadTitle();v.quit=asked||(v.held&&!m_out.Left());
    using P=friend_out::Phase;using Do=friend_out::Do;
    if(m_out.phase==P::Leaving)v.copyGone=NativeOwnersIdle(m_ingressReady)&&!*PlayerOwnersBusy();
    if(m_out.phase==P::Title){const auto* here=level_transition_native::WorldLevel();v.inTitle=here&&!std::strcmp(here->level,"FRONTEND");v.rests=OwnProfileRests();}
    if(m_out.phase==P::Profile){const auto s=OwnProfileState();v.read=s==OwnProfile::Read;v.failed=s==OwnProfile::Failed;}
    const auto before=m_out.phase;const auto next=m_out.Step(v,GetTickCount64());
    // Out of co-op: the state this mod is in with "net mode off". Every hook asks one of the channels that are reset here.
    const auto switchOff=[&]{m_playedTogether=false;m_connectLobby=0;Stop();SteamLobby::Get().Shutdown();save_guard::TwinForgetCaptured();};
    switch(next){
    case Do::EndCoop:if(!LoadChannelLeave(kLeftByHand))AIMP_INFO("session: this player leaves co-op; there was no session with the host to end");break;
    case Do::Go:OwnLoadRun("the partner's copy is gone");break;
    case Do::GiveUp:if(!OwnLoadTitleGiveUp("the partner's copy never goes")){OwnLoadRun("without the partner's copy");m_out.To(P::Title,GetTickCount64());}   // the credits: there is no world to stay in
        FullPlayerBootstrapInputClear();break;
    case Do::SwitchOff:switchOff();OwnProfileReadBack();break;
    case Do::FreeSaves:save_guard::SetBlocked(false);break;
    case Do::KeepBlocked:switchOff();break;
    case Do::Nothing:break;
    }
    if(m_out.phase!=before)AIMP_WARN("session: this player has left co-op: %s%s",friend_out::Name(m_out.phase),m_out.phase==P::Out?"; its own campaign is played and saved from here on":"");
    // A save it chose in the menu meanwhile.
    if(!m_out.HoldsLoads()&&(before==P::Title||before==P::Profile)&&OwnLoadHeld()&&!OwnLoadTitle())OwnLoadRun("this game's own files are its own again");
}
// Clothes and space suits (game/player_swap.h): the level wants another player body on this machine.
void Session::TickPlayerSwap(bool host){
    const auto load=LoadChannelRead();player_swap::View v;
    v.live=Config::Get().multiplayerAlpha&&load.enabled&&!load.restartRequired&&
        ((load.hostNonce&&load.clientNonce)||load.transitioning||load.transitionImageWait||load.suspended||LoadChannelPeerJoining());
    PlayerSwapPolicy(v.live&&Config::Get().playerSwap&&(!m_relink||m_round.Holds()));
    v.host=host;v.playing=load.gameplayReady;v.transitioning=load.transitioning;v.suspended=load.suspended;v.imageWait=load.transitionImageWait;
    if(load.swapRequests!=m_swapRequestsSeen){m_swapRequestsSeen=load.swapRequests;const char* why="";
        if(v.live&&v.playing&&!LoadChannelSwapBegin(&why))LoadChannelAbort("player_swap_cycle_refused");}
    if(PlayerRoundAble()){m_swapAsked=false;return;}   // TickPlayerRound
    if(!PlayerSwapHeld(&v.heldMs)){m_swapAsked=false;return;}
    v.asked=m_swapAsked;const char* why="";
    switch(player_swap::Decide(v)){
    case player_swap::Act::Release:PlayerSwapRelease("no partner");break;
    // A host whose cycle cannot open retires the partner (it keeps its world, the partner joins again) and goes on alone.
    case player_swap::Act::Begin:if(!LoadChannelSwapBegin(&why)){AIMP_WARN("session: the player swap has no cycle of its own (%s)",why);LoadChannelAbort("player_swap_cycle_refused");}break;
    case player_swap::Act::GiveUp:LoadChannelAbort(host?"player_swap_during_admission":"player_swap_unanswered");break;
    case player_swap::Act::Discard:PlayerSwapDiscard("the host's image brings the new player");break;
    case player_swap::Act::Ask:m_swapAsked=true;LoadChannelSwapRequest();break;
    case player_swap::Act::Wait:break;
    }
}
// --- The own player is replaced (net/local_swap.h) ---------------------------------------------------------------------------------
bool Session::PlayerRoundAble() const{
    const auto& c=Config::Get();const auto load=LoadChannelRead();
    return c.multiplayerAlpha&&c.playerSwap&&c.playerSwapMode=="local"&&load.enabled&&load.gameplayReady&&!load.transitioning&&!load.suspended&&
        !load.transitionImageWait&&!load.restartRequired&&m_bootstrapArmed&&!m_bootstrapFailed&&m_ingressReady&&!m_npcOut&&!m_roundOut&&WorldReady()&&
        (m_relink||!SpectateAnyDown());   // a player who is down is brought back by the host's image, as before
}
void Session::RetireForPlayerRound(){
    m_gameplayReady=m_nativeReady=m_peerReady=m_commitSent=m_commitReceived=m_ackReceived=m_activeReceived=m_nativeCommitted=false;
    m_relink=true;m_relinkAt=0;m_blocking="";m_blockingSince=0;m_blockingTold=false;m_bootstrapState="player_replaced";
    FullPlayerCopyNpcsStay(true);JoinArrivalBesideOwn(0,true);
    FeatureRecoveryReset();NativeEventChannelReset();
    HidingKillChannelReset();HidingChannelReset();ToolChannelReset();AccessChannelReset();PickupChannelReset();AlienChannelReset();
    NativePlayerHealthBootstrapClear();FullPlayerRemoteSetGameplayReady(false);PlayerChannelReset();
    NpcHearingReset();OwnActsReset();DirectorExposureReset();NpcVoiceReset();NpcTensionReset();NpcNativeActionReset();NpcAttackPacingReset();SpectateReset();
    PlayerTeleportCancel();
}
// Both own players stand and no copy is left: the players' part of an admission once more, in the same load cycle.
bool Session::OpenPlayerLink(){
    const auto& k=m_bootstrapKey;FullPlayerCopyNpcsStay(false);
    if(!HostsThisGame()&&(!NativePlayerHealthBootstrapBegin(k.host,k.hostNonce,k.clientNonce,k.sequence,k.generation,true)||
       !NativePlayerHealthBootstrapWorldReady(k.host,k.hostNonce,k.clientNonce,k.sequence,k.generation)))return false;
    FullPlayerBootstrapInputBegin(k.generation);
    const auto now=GetTickCount();m_relinkAt=m_bootstrapWorldAt=now?now:1;m_nextBootstrapSend=0;m_bootstrapSaid=0;m_bootstrapState="linking_the_players_again";return true;
}
void Session::SendPlayerRound(){
    local_swap::Message m;m.kind=m_round.Says();m.hostNonce=m_bootstrapKey.hostNonce;m.clientNonce=m_bootstrapKey.clientNonce;m.sequence=m_bootstrapKey.sequence;m.round=m_round.round;
    if(uint32_t pair[2]{};(m_round.own||PlayerSwapHeld())&&PlayerSwapPair(pair)){m.leaf=pair[0];m.parent=pair[1];}
    uint8_t b[local_swap::Bytes];if(local_swap::Encode(m,b,sizeof(b)))SteamTransport::Get().Send(m_bootstrapPeer,b,sizeof(b),P2PSend::Reliable);
}
bool Session::HandlePlayerRound(uint64_t sender,const uint8_t* data,uint32_t size){
    if(!local_swap::Is(data,size))return false;
    local_swap::Message m;const auto& k=m_bootstrapKey;
    // One that comes too early for this game (it is not in yet) is said again.
    if(sender==m_bootstrapPeer&&local_swap::Decode(data,size,m)&&m.hostNonce==k.hostNonce&&m.clientNonce==k.clientNonce&&m.sequence==k.sequence&&PlayerRoundAble())m_round.Heard(m);
    ++m_recv;return true;
}
void Session::TickPlayerRound(){
    if(!PlayerRoundAble()){if(m_round.Active())m_round.Cancel("the session changes");return;}
    using local_swap::Phase;using local_swap::Act;
    const bool host=HostsThisGame();const auto generation=CharacterSpawnGeneration();
    local_swap::In in;in.held=PlayerSwapHeld();in.running=PlayerSwapRuns();in.playing=m_gameplayReady;in.follows=!host;
    const char* busy="";static const char* told="";
    if(m_round.phase==Phase::Clearing){busy=PlayerOwnersBusy();in.cleared=!*busy;
        if(std::strcmp(busy,told)){told=busy;if(*busy)AIMP_INFO("player round %u: the copy goes, waiting for %s",m_round.round,busy);}}
    if(m_round.phase==Phase::Clearing||m_round.phase==Phase::Body||m_round.phase==Phase::Here){
        in.stands=!in.running&&!in.held&&PlayerSwapOwnStands()&&(!m_round.own||PlayerSwapStands())&&CheckpointWorldReady(generation);
        // The script may go on with the new player (the helmet): it says nothing about itself meanwhile, and both stand in one spot.
        if(in.stands&&m_round.own)in.stands=host?!JoinArrivalHostBusy():JoinArrivalBesideOwn(generation,false);}
    const bool partner=int32_t(m_round.Newest()-m_round.round)>0;
    switch(m_round.Step(in,GetTickCount())){
    case Act::Begin:
        AIMP_WARN("player round %u: %s player is replaced by the level; the partner's copy goes, everything else goes on",m_round.round,in.held?"this game's":partner?"the other game's":"a");
        told="";RetireForPlayerRound();break;
    case Act::Release:PlayerSwapRelease("no copy stands beside this player");break;
    case Act::Follow:{const uint32_t pair[2]={m_round.peerLeaf,m_round.peerParent};
        if(!PlayerSwapFollow(pair))AIMP_WARN("player round %u: the host's despawn cannot run here",m_round.round);
        else if(const auto* scene=local_swap::SceneOf(pair[0],pair[1]))BeatRelayDropOnce(scene->zoneLeaf,scene->zoneParent,local_swap::kZoneLoadedKey,local_swap::SceneMs);
        break;}
    case Act::Open:
        AIMP_INFO("player round %u: both players stand %u ms after its begin (copy gone after %u ms, own new player %u ms); linked again",m_round.round,m_round.hereMs,m_round.clearMs,m_round.bodyMs);
        if(OpenPlayerLink())break;
        m_round.Cancel("the health of the own player cannot be held");[[fallthrough]];
    case Act::Image:{
        ++m_roundsBack;m_roundOut=true;const char* why="";
        AIMP_WARN("player round %u: %s%s%s; the friend loads the host's image instead",m_round.round,m_round.why,*busy?": ":"",busy);
        if(!host)LoadChannelSwapRequest();else if(!LoadChannelSwapBegin(&why))LoadChannelAbort("player_swap_cycle_refused");
        break;}
    case Act::Done:
        ++m_roundsDone;m_relink=false;m_relinkAt=0;
        AIMP_WARN("player round %u: the partner is back %u ms after its begin (copy gone %u, own new player %u, both stand %u); nothing was loaded",m_round.round,m_round.totalMs,m_round.clearMs,m_round.bodyMs,m_round.hereMs);break;
    case Act::None:break;
    }
    if(m_round.tell)SendPlayerRound();
    PlayerSwapPolicy(Config::Get().playerSwap&&(!m_relink||m_round.Holds()));
}
std::string Session::PlayerRoundJson() const{
    char out[420];const auto& r=m_round;
    std::snprintf(out,sizeof(out),",\"round\":{\"mode\":\"%s\",\"phase\":\"%s\",\"round\":%u,\"done\":%u,\"back\":%u,\"own\":%s,\"clearMs\":%u,\"bodyMs\":%u,\"hereMs\":%u,\"totalMs\":%u,\"why\":\"%s\"}",
        Config::Get().playerSwapMode.c_str(),local_swap::Name(r.phase),r.round,m_roundsDone,m_roundsBack,r.own?"true":"false",r.clearMs,r.bodyMs,r.hereMs,r.totalMs,r.why);
    return out;
}
void Session::RetireForLevelTransition(){
    // What a failed admission tears down, without its Abort or restart: the load channel drains
    // instead, and its next cycle (sequence+1) arms a fresh bootstrap for the destination level.
    ResetGameplayAdmission();NpcPositionChannelEnable(false);PlayerChannelReset();DoorChannelReset();
    NpcHearingReset();OwnActsReset();DirectorExposureReset();NpcVoiceReset();NpcTensionReset();NpcNativeActionReset();StoryTriggersReset();LiftRidesReset();SceneRelayReset();BeatRelayReset();MovieRelayReset();RewireRelayReset();ContainerDoorsReset();EndingReset();OwnDeathReset();VentAmbushReset();DeviceScreensReset();GiveItemReset();SharedRecordingsReset();DeviceInUseReset();SpectateReset();ObjectiveMirrorReset();WorldActivityReset();NpcAttackPacingReset();
    DoorCancelPending();AuthoredAlienCancelObservation();PlayerTeleportCancel();
    m_gameplayReady=false;m_worldSettleSince=0;m_nextDoorArm=0;
    AIMP_WARN("session: level transition: gameplay admission, the copy and every channel retired for the switch (no restart)");
}
void Session::LeaveOut(feature_recovery::Feature feature,const char* why){
    using feature_recovery::Feature;
    if(feature==Feature::Npc){   // the holds of this admission go with it: until the channel is up again both games run their own
        m_npcOut=true;FeatureRecoveryLeaveOut(feature,why);
        // The host's must live. A friend's stand still until the channel is up again and takes them over: set loose they walk off by
        // themselves, and a body in the middle of a walk is never taken over (its walk cannot end while it is held; 3 of 8 for good,
        // twin). Bounded: TickHeldNpcs, and the hold's own end (kBootstrapHoldMs).
        const auto held=NpcReplicaBootstrapRead();
        if(!HostsThisGame()&&held.active&&!held.failed){const auto now=GetTickCount();m_npcHeldSince=now?now:1;}
        else NpcReplicaBootstrapReset();
        if(!m_bootstrapWorldAt&&m_ingressReady){const auto now=GetTickCount();m_bootstrapWorldAt=now?now:1;}
        return;}
    if(feature==Feature::Hiding)FeatureRecoveryLeaveOut(Feature::HidingKill,why);   // it borrows the hiding's graph
    FeatureRecoveryLeaveOut(feature,why);
}
void Session::TickHeldNpcs(){
    if(!m_npcHeldSince)return;
    constexpr uint32_t kHeldMs=60000;const auto held=NpcReplicaBootstrapRead();const uint32_t now=GetTickCount(),since=now-m_npcHeldSince;
    const NpcReplicaBootstrapKey key{m_bootstrapKey.host,m_bootstrapKey.hostNonce,m_bootstrapKey.clientNonce,m_bootstrapKey.sequence,m_bootstrapKey.generation,true};
    const bool running=m_gameplayReady&&FeatureRecoveryRunning(feature_recovery::Feature::Npc);
    if(running&&NpcReplicaBootstrapCommit(key)){AIMP_INFO("session: the host's NPCs take over the ones that stood still here for %u ms",since);m_npcHeldSince=0;return;}
    if(held.active&&!held.failed&&since<kHeldMs+(m_gameplayReady?0:kHeldMs))return;
    AIMP_WARN("session: the NPCs of this game stood still for %u ms without the host's (%s); they live by themselves again",since,held.state?held.state:"gone");
    NpcReplicaBootstrapReset();m_npcHeldSince=0;
}
const char* Session::JoinWait(uint32_t& ms) const{
    ms=0;const auto load=LoadChannelRead();static const char* cause="";static uint32_t since=0;const auto now=GetTickCount();
    const char* what="";
    if(load.enabled&&load.host&&load.peer&&!HostsThisGame()&&!m_gameplayReady&&!m_relink&&!load.restartRequired)
        what=load.gameplayReady?(m_ingressReady&&*m_blocking?m_blocking:"admission"):load.transitioning?"clearing_up":
            !std::strcmp(load.state,"waiting_for_matching_peer")?(!std::strcmp(load.transferState,"receiving_host_checkpoint")?"receiving_the_world":"the_hosts_answer"):
            !std::strcmp(load.state,"waiting_for_ready_barrier")?"the_hosts_game":"loading";
    if(!*what){cause="";since=0;return what;}
    // On the way into the next level the game shows its own loading screen: words only for what comes after it.
    if((load.transitionCycle||(load.transitioning&&std::strcmp(load.transitionMode,"retry")))&&(!std::strcmp(what,"loading")||!std::strcmp(what,"clearing_up")||!std::strcmp(what,"the_hosts_game"))){cause="";since=0;return "";}
    if(!since||std::strcmp(cause,what)){if(!since)since=now?now:1;cause=what;}   // the whole wait counts, not each part of it
    ms=now-since;return what;
}
void Session::FailGameplayAdmission(const char* reason){
    if(m_bootstrapFailed)return;
    // A friend asks again in the same process, whether it never got in (LoadChannelRetry) or has played already (LoadChannelComeBack):
    // its game goes on, only the attempt or the session is over.
    if(!HostsThisGame()){
        static char attempt[200];std::snprintf(attempt,sizeof(attempt),"%s",reason);
        if(LoadChannelRead().playedTogether?LoadChannelComeBack(attempt):!m_gameplayReady&&LoadChannelRetry(attempt)){
            m_bootstrapState=attempt;m_gameplayReady=m_ingressReady=m_nativeReady=false;return;}}
    // Persistent: several callers format their reason into a buffer of their own.
    static char kept[200];std::snprintf(kept,sizeof(kept),"%s",reason);reason=kept;
    m_bootstrapFailed=true;m_gameplayReady=m_ingressReady=m_nativeReady=false;m_bootstrapState=reason;
    LoadChannelAbort(reason);
    NpcReplicaBootstrapReset();NativePlayerHealthBootstrapClear();
    // Failed NPC channels retain their exact-epoch terminal Abort retry queue.
    // Their native ownership is already revoked; let the ordinary tick drain it.
    if(!NpcPositionChannelRead().failed)NpcPositionChannelEnable(false);
    NativeEventChannelReset();
    HidingKillChannelReset();HidingChannelReset();ToolChannelReset();AccessChannelReset();PickupChannelReset();AlienChannelReset();PlayerChannelReset();DoorChannelReset();NpcHearingReset();OwnActsReset();DirectorExposureReset();NpcVoiceReset();NpcTensionReset();NpcNativeActionReset();StoryTriggersReset();LiftRidesReset();SceneRelayReset();BeatRelayReset();MovieRelayReset();RewireRelayReset();ContainerDoorsReset();EndingReset();OwnDeathReset();VentAmbushReset();DeviceScreensReset();GiveItemReset();SharedRecordingsReset();DeviceInUseReset();SpectateReset();ObjectiveMirrorReset();WorldActivityReset();NpcAttackPacingReset();
    FullPlayerRemoteSetGameplayReady(false);
    // Keep the exact generation's local ordinary input neutral until explicit
    // session stop/restart. No pre-commit button sample is restored on failure.
    // (A host plays on: it waits for its friend again, TickPeerSuspension, and its input is its own.)
    if(HostsThisGame()){FullPlayerBootstrapInputClear();AIMP_ERR("multiplayer gameplay admission failed: %s; the host plays on",reason);}
    else AIMP_ERR("multiplayer gameplay admission failed: %s; restart required",reason);
}
bool Session::HostsThisGame() const{
    const auto self=SteamTransport::Get().SelfSteamId();const auto load=LoadChannelRead();
    if(!self)return false;
    if(load.host||m_bootstrapKey.host)return load.host==self||m_bootstrapKey.host==self;
    return Config::Get().mode=="host";
}
// The load barrier can end for good on a host too (its own load of a save, a copy that would not go in time). Its game goes on:
// after a moment the barrier returns to waiting for a partner instead of leaving a dead session behind.
void Session::TickHostKeep(){
    const auto load=LoadChannelRead();const auto now=GetTickCount();
    uint32_t health=1,maximum=0;const bool read=NativePlayerHealthOwn(health,maximum);
    const bool alive=read?health!=0:!FullPlayerLocalDeathSeen();
    if(!load.restartRequired||load.suspended||!HostsThisGame()||!alive){m_hostKeepSince=0;return;}
    if(!m_hostKeepSince)m_hostKeepSince=now?now:1;
    // One that ended on purpose (a level exit nobody could take along): once the friend has been told and the exit is taken. It kept
    // every friend out until the host's game was started again.
    if(now-m_hostKeepSince<(load.concluded?10000u:1500u))return;
    m_hostKeepSince=0;LoadChannelHostKeep();
}
bool Session::TickPartnerRest(const char* blocker){
    const auto load=LoadChannelRead();const uint32_t now=GetTickCount(),generation=CharacterSpawnGeneration();
    if(FullPlayerRemoteGetSnapshot().active||!generation||generation==UINT32_MAX){m_owners={};m_restSince=0;m_waiveTold=false;return false;}
    auto rest=FullPlayerCopyRestRead();
    // Nothing seems left, and yet no copy could be built: what the last one kept for the next names another world or another own player
    // (clothes changed while alone, a level loaded alone). Asked once a second, believed after ten.
    if(rest==FullPlayerCopyRest::None&&now-m_allowedAt>=1000){m_allowedAt=now;
        if(FullPlayerCopyAllowed(generation))m_refusedSince=0;else if(!m_refusedSince)m_refusedSince=now?now:1;}
    // (While a load still carries the last copy's catalogs it is the load channel that proves them, or gives them up.)
    if(rest!=FullPlayerCopyRest::None||(load.catalogCommitted&&!load.catalogReady))m_refusedSince=0;
    else if(m_refusedSince&&now-m_refusedSince>=10000)rest=FullPlayerCopyRest::Abandon;
    if(rest==FullPlayerCopyRest::NewWorld||rest==FullPlayerCopyRest::Abandon){
        // Not into the middle of a load: the engine is still building that world.
        const auto checkpoint=CheckpointRead();const bool stands=checkpoint.valid&&!checkpoint.LoadInFlight()&&CheckpointWorldReady(generation);
        if(!stands)m_restSince=0;else if(!m_restSince)m_restSince=now?now:1;
        else if(now-m_restSince>=joinable::kSettleMs){
            const bool newWorld=rest==FullPlayerCopyRest::NewWorld;
            const char* refused=FullPlayerCopyStartOver(newWorld?"its world is gone":"its retirement could not be proven");
            if(!*refused){LoadChannelCopyStartedOver();PartnerForget("",newWorld);m_owners={};m_restSince=m_refusedSince=0;m_restRefused="";blocker="";}
            else if(std::strcmp(refused,m_restRefused)){m_restRefused=refused;AIMP_INFO("session: the last copy cannot be abandoned in this frame: %s",refused);}
        }
    }else m_restSince=0;
    // What the features still hold. (Those of an admission under way are its own.)
    if(m_bootstrapArmed&&!m_bootstrapFailed&&load.gameplayReady){m_owners={};m_waiveTold=false;return false;}
    const bool copy=rest!=FullPlayerCopyRest::None||CharacterSpawnGetSnapshot().requestedId!=0||!std::strcmp(blocker,"native_hooks");
    const bool newWorld=m_owners.since&&m_owners.generation!=generation;
    const bool ready=!newWorld||CheckpointWorldReady(generation);
    switch(m_owners.Step(blocker,copy,generation,ready,now)){
    case joinable::Owners::Act::Forget:PartnerForget(blocker,newWorld);return false;
    case joinable::Owners::Act::Waive:
        if(!m_waiveTold){m_waiveTold=true;AIMP_WARN("session: %s of the last session has not ended after %u s; a friend is taken in all the same",blocker,(now-m_owners.since)/1000);}
        return true;
    default:if(!*blocker)m_waiveTold=false;return false;
    }
}
// Twin only (twin-drain-hold:<ms>): something of the partner's copy is not done for so long in this machine's next drain.
namespace {uint32_t twinDrainHoldMs=0,twinDrainSince=0;}
const char* SessionTwinDrainHold(const char* ms){
    if(twin::Active()&&!std::strcmp(ms,"copy")){FullPlayerCopyTwinStays();return "drain_hold_armed";}
    char* end=nullptr;const auto value=std::strtoul(ms,&end,10);if(!twin::Active()||end==ms||*end||value>120000)return "drain_hold_bad_argument";
    twinDrainHoldMs=uint32_t(value);twinDrainSince=0;return "drain_hold_armed";
}
bool TwinDrainHolds(const LoadChannelSnapshot& load){
    if(!twinDrainHoldMs)return false;
    if(!load.draining){if(twinDrainSince)twinDrainHoldMs=twinDrainSince=0;return false;}
    const auto now=GetTickCount();if(!twinDrainSince)twinDrainSince=now?now:1;
    return uint32_t(now-twinDrainSince)<twinDrainHoldMs;
}
// What holds the drain of a level change, a game over or a change of clothes: about two seconds each (net/drain_policy.h).
void Session::TickDrain(const char* busy){
    const auto load=LoadChannelRead();if(!load.draining||!load.transitioning){m_drain={};return;}
    const char* hold=*busy?busy:load.drainHold;
    // A grab that still runs goes by its own name, also when the copy, its replica or its channel is named first: no level is unloaded under it.
    if(const char* grab=*busy?NpcPairedNativeBusyReason():"";drain_policy::Grab(grab))hold=grab;
    switch(m_drain.Step(hold,GetTickCount())){
    case drain_policy::Act::Forget:PartnerForget(hold,false);break;
    case drain_policy::Act::LetGo:AIMP_WARN("session: the change does not wait for %s any longer; the partner's body goes",hold);FullPlayerCopyLetGo();break;
    case drain_policy::Act::Abandon:LoadChannelDrainAbandon(hold);break;
    default:break;
    }
}
void Session::SayWhoWaits(){
    const auto now=GetTickCount();const auto load=LoadChannelRead();
    const char* cause=!HostsThisGame()||m_gameplayReady?"":load.gameplayReady?(m_ingressReady&&*m_blocking?m_blocking:m_bootstrapState):LoadChannelFriendWaitsFor();
    if(m_waits.Due(cause,now))AIMP_WARN("multiplayer: the friend is not in yet, after %u s this host still waits for: %s%s",joinable::Said::kSayMs/1000,cause,
        load.suspended?" (the last copy is being removed)":"");
}
void Session::TickPeerSuspension(){
    const auto load=LoadChannelRead();
    if(m_playerResetPending&&!FullPlayerCopyDeathSettling()){m_playerResetPending=false;PlayerChannelReset();}
    // A failed NPC channel kept its failure for good, and Tick tells the load barrier "not idle, restart required" as long as it
    // does: a host whose partner left could never finish (restarted 75 s later). Its last Aborts go out first.
    if(load.suspended&&NpcPositionChannelRead().failed&&!NpcPositionChannelAbortsPending()){
        AIMP_INFO("session: the failed NPC channel (%s) of the partner that left is reset",NpcPositionChannelRead().state);
        NpcPositionChannelEnable(false);ResetGameplayAdmission();}
    if(load.suspensions==m_suspensionsSeen)return;
    m_suspensionsSeen=load.suspensions;
    // The same channel retirement as a failed admission (the copy is retired by
    // PlayerChannelReset), but the session and the host's world stay; the
    // bootstrap state returns to idle so the next client can be primed, and the
    // host's own input is never held while it waits.
    // A copy that died without a sealed terminal drain (the TEST KILL path
    // fails the drain's identity check at once) is sealed here, before the
    // channel reset drops the identity the seal must match.
    PlayerChannelSealRetiredDeadCopy();
    NpcReplicaBootstrapReset();NativePlayerHealthBootstrapClear();
    // Failed or not: a failed one kept telling the load barrier to restart, so the copy never counted as retired and the host
    // restarted its game 75 s later.
    NpcPositionChannelEnable(false);
    NativeEventChannelReset();
    HidingKillChannelReset();HidingChannelReset();ToolChannelReset();PickupChannelReset();AlienChannelReset();DoorChannelReset();NpcHearingReset();OwnActsReset();DirectorExposureReset();
    // The player channel reset clears what a dying copy's native death phase
    // pins (identity, hiding graphs, equipment): after that death settled.
    if(FullPlayerCopyDeathSettling())m_playerResetPending=true;else PlayerChannelReset();
    ResetGameplayAdmission();m_gameplayReady=false;
    AIMP_WARN("multiplayer: peer retired (%s); the host keeps playing generation %u and waits for a rejoin",
        load.suspendReason,CharacterSpawnGeneration());
}
bool Session::SendGameplayAdmission(gameplay_admission::Kind kind){
    const auto player=PlayerChannelAdmissionRead();
    if(!m_bootstrapArmed||!m_bootstrapPeer||!player.bound||player.generation!=m_bootstrapKey.generation)return false;
    gameplay_admission::Packet packet{kind,m_bootstrapKey,player.localEpoch};uint8_t bytes[gameplay_admission::Bytes];
    return gameplay_admission::Encode(packet,bytes,sizeof(bytes))&&
        SteamTransport::Get().Send(m_bootstrapPeer,bytes,sizeof(bytes),P2PSend::Reliable);
}
bool Session::HandleGameplayAdmission(uint64_t sender,const uint8_t* data,uint32_t size){
    if(!data||size<4||gameplay_admission::Get(data,4)!=gameplay_admission::Magic)return false;
    gameplay_admission::Packet packet;const auto player=PlayerChannelAdmissionRead();
    if(!m_bootstrapArmed||m_bootstrapFailed||!m_ingressReady||sender!=m_bootstrapPeer||
       !gameplay_admission::Decode(data,size,packet)||!gameplay_admission::SameLoad(packet.key,m_bootstrapKey)||
       !player.bound||player.peer!=sender||packet.playerEpoch!=player.peerEpoch||packet.key.generation!=player.peerGeneration)return true;
    const bool host=m_bootstrapKey.host==SteamTransport::Get().SelfSteamId();
    switch(packet.kind){
    case gameplay_admission::Kind::Ready:m_peerReady=true;break;
    case gameplay_admission::Kind::Commit:if(!host)m_commitReceived=true;break;
    case gameplay_admission::Kind::Ack:if(host&&m_peerReady&&m_commitSent)m_ackReceived=true;break;
    case gameplay_admission::Kind::Active:if(!host&&m_commitReceived&&m_nativeCommitted)m_activeReceived=true;break;
    }
    ++m_recv;return true;
}
void Session::TickGameplayAdmission(uint64_t authority){
    if(!m_bootstrapArmed||m_bootstrapFailed||!m_round.LinkOpen())return;
    const auto now=GetTickCount();const auto load=LoadChannelRead();const auto generation=CharacterSpawnGeneration();
    if(authority!=m_bootstrapKey.host||m_avatarPeers.size()!=1||m_avatarPeers[0]!=m_bootstrapPeer||
       load.hostNonce!=m_bootstrapKey.hostNonce||load.clientNonce!=m_bootstrapKey.clientNonce||load.sequence!=m_bootstrapKey.sequence||load.restartRequired){
        FailGameplayAdmission("gameplay_bootstrap_epoch_changed");return;
    }
    const auto npc=NpcReplicaBootstrapRead();const auto health=NativePlayerHealthBootstrapRead();const auto player=PlayerChannelAdmissionRead();
    // The player's own link first: when it goes, every channel behind it reports a changed admission, and the first of those used to
    // be blamed for it ("hiding_admission_changed", twice).
    if(m_gameplayReady&&(player.failed||!player.bound)){
        static char reason[160];
        if(player.failed)FailGameplayAdmission(PlayerFailureReason(player));
        else{std::snprintf(reason,sizeof(reason),"player_link:%s",player.state?player.state:"unbound");FailGameplayAdmission(reason);}
        return;
    }
    if(m_gameplayReady&&FeatureRecoveryTwinSessionFault()){FailGameplayAdmission("twin_injected_session_failure");return;}
    if(m_gameplayReady){
        // One feature's failure is that feature's affair (net/feature_recovery.h).
        if(Config::Get().alienLegacyChannel&&AlienChannelRead().failed){FailGameplayAdmission(AlienChannelRead().reason);return;}
        if(HidingKillChannelRead().ready)PlayerHidingKillNativeSetRecoverable(true);
        FeatureRecoveryTick(authority,m_avatarPeers.data(),static_cast<unsigned>(m_avatarPeers.size()));
        // Both belong to the admission that is over: an authored script that cannot be queued any more is lost, nothing else.
        if((npc.failed||health.failed)&&!m_bootstrapFaultSeen){m_bootstrapFaultSeen=true;
            AIMP_WARN("multiplayer gameplay: %s after admission; the session goes on",npc.failed?(npc.state?npc.state:"npc_bootstrap_failed"):(health.reason?health.reason:"health_bootstrap_failed"));}
    }else{
    // Before gameplay a feature's failure is that feature's affair as well: the friend comes in without it. Only the player's own link
    // and life end an attempt.
    using feature_recovery::Feature;
    const auto out=[&](Feature f,bool failed,const char* why){if(failed&&FeatureRecoveryRunning(f))LeaveOut(f,why);};
    {const auto pickups=PickupChannelRead();out(Feature::Pickups,pickups.failed,pickups.reason);
     const auto tools=ToolChannelRead();out(Feature::Tools,tools.failed,tools.reason);
     const auto alien=AlienChannelRead();out(Feature::Alien,alien.failed,alien.reason);
     const auto senses=AlienPerceptionRead();out(Feature::Alien,senses.failed,senses.state);
     const auto hiding=HidingChannelRead();out(Feature::Hiding,hiding.failed,hiding.reason);
     const auto kill=HidingKillChannelRead();out(Feature::HidingKill,kill.failed,kill.reason);
     const auto thrown=FullPlayerThrownRead();out(Feature::Thrown,thrown.failed,thrown.reason);
     const auto explosion=FullPlayerExplosionRead();out(Feature::Explosion,explosion.failed,explosion.reason);
     out(Feature::Doors,DoorNativeReferencesFailed(),"door_reference_lifetime_changed");
     const auto channel=NpcPositionChannelRead();
     if(!m_npcOut&&(npc.failed||channel.failed))LeaveOut(Feature::Npc,npc.failed?(npc.state?npc.state:"npc_bootstrap_failed"):(channel.state?channel.state:"npc_channel_failed"));}
    if(player.failed&&!LoadChannelLeavesCopy()){FailGameplayAdmission(PlayerFailureReason(player));return;}
    if(m_ingressReady&&player.bound&&FeatureRecoveryTwinAttemptFault()){FailGameplayAdmission("admission_attempt_over:twin_injected");return;}
    if(health.failed){static char reason[160];
        std::snprintf(reason,sizeof(reason),"gameplay_bootstrap_native_failure:health_bootstrap:%s",health.reason?health.reason:"");FailGameplayAdmission(reason);return;}
    }
    if(!m_ingressReady){
        if(now-m_bootstrapStarted>135000)FailGameplayAdmission("gameplay_bootstrap_load_timeout");
        return;
    }
    using feature_recovery::Feature;
    if(generation!=m_bootstrapKey.generation){FailGameplayAdmission("gameplay_bootstrap_generation_changed");return;}
    if(!m_npcOut){
        if(!npc.worldReady){FailGameplayAdmission("gameplay_bootstrap_world_receipt_missing");return;}
        m_bootstrapWorldAt=m_relinkAt?m_relinkAt:npc.worldReadyAt;}
    const bool host=authority==SteamTransport::Get().SelfSteamId();
    const bool outcomes=host||(health.bound&&!health.failed&&(health.active||health.transferred));
    // Prime managed pickup ownership before either endpoint advertises Ready.
    // Native callbacks remain held until the final local input handoff below.
    // Same order and short-circuit as before; `blocking` names the first binding not ready.
    const auto* ids=m_avatarPeers.data();const auto n=static_cast<unsigned>(m_avatarPeers.size());
    // Prepared unless it is left out; true: it still keeps the friend waiting.
    const auto prepare=[&](Feature f,bool(*step)(uint64_t,const uint64_t*,unsigned)){
        return FeatureRecoveryRunning(f)&&(!step(authority,ids,n)||FeatureRecoveryTwinHolds(f));};
    const char* blocking=!player.ready?(!player.bound?"player_bound":!player.physical?"player_physical":!player.equipmentLocal?"player_equipment_local":
        !player.equipmentPeer?"player_equipment_peer":!player.health?"player_health":player.failed?"player_failed":"player_held"):
        m_gameplayReady?nullptr:   // each channel prepares itself from here on, or is being brought up again
        !outcomes?"outcomes":!m_relinkAt&&!m_npcOut&&(!npc.ready||FeatureRecoveryTwinHolds(Feature::Npc))?"npc":
        !m_relinkAt&&!m_npcOut&&!NpcPositionChannelBootstrapReady(authority,generation)?"npc_position":
        prepare(Feature::Pickups,&PickupChannelPrepare)?"pickups":prepare(Feature::Tools,&ToolChannelPrepare)?"tools":
        prepare(Feature::Alien,&AlienChannelPrepare)?"alien":prepare(Feature::Hiding,&HidingChannelPrepare)?"hiding":
        prepare(Feature::HidingKill,&HidingKillChannelPrepare)?"hiding_kill":nullptr;
    m_nativeReady=blocking==nullptr;
    // One binding after the other, each with its own patience; then the friend comes in without it (joinable_policy.h).
    if(const char* name=blocking?blocking:"";std::strcmp(name,m_blocking)){m_blocking=name;m_blockingSince=now;m_blockingTold=false;}
    else if(blocking){
        const uint32_t waited=now-m_blockingSince;
        if(waited>5000&&!m_blockingTold){m_blockingTold=true;
            AIMP_INFO("multiplayer gameplay admission: native bindings still wait for %s after 5 s",blocking);}
        if(!m_gameplayReady){
            const auto is=[&](const char* n){return !std::strcmp(blocking,n);};
            const Feature feature=is("pickups")?Feature::Pickups:is("tools")?Feature::Tools:is("alien")?Feature::Alien:is("hiding")?Feature::Hiding:
                is("hiding_kill")?Feature::HidingKill:is("npc")||is("npc_position")?Feature::Npc:Feature(0);
            if(uint8_t(feature)){
                // The NPCs decide about their own stragglers within 8 to 16 s (npc_position_channel.cpp).
                if(waited>(feature==Feature::Npc?2*joinable::kFeaturePatienceMs:joinable::kFeaturePatienceMs)){
                    static char why[80];std::snprintf(why,sizeof(why),"%s_not_ready_in_%u_s",blocking,waited/1000);LeaveOut(feature,why);}
            }else if(is("player_equipment_local")||is("player_equipment_peer")){
                if(waited>joinable::kEquipmentPatienceMs){PlayerChannelWaiveEquipment();
                    AIMP_WARN("multiplayer gameplay admission: %s does not come (%s); the friend comes in without it, it follows by itself",blocking,FullPlayerEquipmentRead().reason);}
            }else if(waited>joinable::kMandatoryMs&&!is("player_held")){
                // The two bodies, their life and the link between them are the session: without them there is nothing to come into. The attempt
                // is over, the next one follows (the friend's: LoadChannelRetry; the host's world and process stay as they are).
                static char reason[96];std::snprintf(reason,sizeof(reason),"admission_attempt_over:%s",blocking);FailGameplayAdmission(reason);return;}
        }
    }
    if(m_gameplayReady){
        // Active is idempotent and retried so losing its first transport enqueue
        // cannot leave the client waiting after the host has accepted its Ack.
        if(host&&int32_t(now-m_nextBootstrapSend)>=0){SendGameplayAdmission(gameplay_admission::Kind::Active);m_nextBootstrapSend=now+500;}
        return;
    }
    // Longer than both games' patience together: the other one does not answer.
    if(now-m_bootstrapWorldAt>130000){FailGameplayAdmission("admission_attempt_over:no_agreement_with_the_other_game");return;}
    if(!m_nativeReady){m_bootstrapState="waiting_for_native_bindings";return;}
    const NpcReplicaBootstrapKey key{authority,m_bootstrapKey.hostNonce,m_bootstrapKey.clientNonce,m_bootstrapKey.sequence,generation,!host};
    const auto open=[&](Feature f,bool(*step)(),const char* why){if(FeatureRecoveryRunning(f)&&!step())LeaveOut(f,why);};
    const auto openAll=[&]{open(Feature::Pickups,&PickupChannelGameplayOpen,"pickup_bootstrap_commit_refused");
        open(Feature::Tools,&ToolChannelGameplayOpen,"tool_bootstrap_commit_refused");open(Feature::Alien,&AlienChannelGameplayOpen,"alien_bootstrap_commit_refused");
        open(Feature::Hiding,&HidingChannelGameplayOpen,"hiding_bootstrap_commit_refused");};
    if(host){
        if(m_ackReceived&&m_peerReady){
            if(!PlayerChannelGameplayOpen()){
                m_bootstrapState="waiting_for_fresh_source_journal";return;
            }
            openAll();
            if(!m_npcOut&&!m_relinkAt&&!NpcReplicaBootstrapCommit(key))LeaveOut(Feature::Npc,"npc_bootstrap_commit_refused");
            m_nativeCommitted=true;
            if(!SendGameplayAdmission(gameplay_admission::Kind::Active)){m_bootstrapState="waiting_to_send_active";return;}
            m_gameplayReady=true;m_bootstrapState="gameplay_ready";
        }else m_bootstrapState=m_peerReady?"waiting_for_client_commit_ack":"waiting_for_peer_native_ready";
    }else if(m_commitReceived){
        if(!m_nativeCommitted){
            if(!NativePlayerHealthBootstrapTransfer(authority,m_bootstrapKey.hostNonce,m_bootstrapKey.clientNonce,
                m_bootstrapKey.sequence,player.peerEpoch,generation)){
                FailGameplayAdmission("native_bootstrap_handoff_refused");return;
            }
            if(!m_npcOut&&!m_relinkAt&&!NpcReplicaBootstrapCommit(key))LeaveOut(Feature::Npc,"npc_bootstrap_commit_refused");
            m_nativeCommitted=true;
        }
        if(m_activeReceived){m_gameplayReady=true;m_bootstrapState="gameplay_ready";}
        else m_bootstrapState="waiting_for_host_active";
    }else m_bootstrapState="waiting_for_host_commit";
    if(m_gameplayReady){
        // Native action service may run between Presents. Arm the new journal
        // before lifting the local hold, so the first admitted edge is captured.
        if(!host&&!PlayerChannelGameplayOpen()){
            m_gameplayReady=false;m_bootstrapState="waiting_for_fresh_source_journal";return;
        }
        openAll();LoadChannelNoteAdmitted();
        // A friend who joins a host that plays has no opening to fade in from: what its new world began with (a death's black, a fade of the
        // place the host stands in) is over at once. At a level change both are in the level's own beginning.
        if(const auto load=LoadChannelRead();!host&&!m_relinkAt&&load.hostStays&&std::strcmp(load.transitionMode,"image"))PlayerSwapEndFade("a friend joins a host that plays");
        FullPlayerBootstrapInputEnd(generation);FullPlayerRemoteSetGameplayReady(true);
        AIMP_INFO("multiplayer gameplay admitted: host=%llu hostNonce=%llu clientNonce=%llu load=%u generation=%u; native NPC/player health/equipment ready%s",
            authority,m_bootstrapKey.hostNonce,m_bootstrapKey.clientNonce,m_bootstrapKey.sequence,generation,
            FeatureRecoveryLeftOut()||player.waived?" EXCEPT what was left out above":"");
        m_nextBootstrapSend=now+500;return;
    }
    const auto kind=host?(m_peerReady?gameplay_admission::Kind::Commit:gameplay_admission::Kind::Ready):
        (m_nativeCommitted?gameplay_admission::Kind::Ack:gameplay_admission::Kind::Ready);
    // Three of these words follow each other; each used to wait for its tenth of a second as well as for the way.
    if(int32_t(now-m_nextBootstrapSend)>=0||uint8_t(kind)!=m_bootstrapSaid){
        m_nextBootstrapSend=now+100;
        if(SendGameplayAdmission(kind)){m_bootstrapSaid=uint8_t(kind);if(kind==gameplay_admission::Kind::Commit)m_commitSent=true;}
    }
}
std::string Session::GameplayAdmissionJson()const{
    const auto npc=NpcReplicaBootstrapRead();const auto health=NativePlayerHealthBootstrapRead();const auto player=PlayerChannelAdmissionRead();
    const auto bit=[](bool value){return value?"true":"false";};std::ostringstream out;
    out<<"{\"armed\":"<<bit(m_bootstrapArmed)<<",\"ingressReady\":"<<bit(m_ingressReady)<<",\"nativeReady\":"<<bit(m_nativeReady)
        <<",\"peerReady\":"<<bit(m_peerReady)<<",\"committed\":"<<bit(m_nativeCommitted)<<",\"gameplayReady\":"<<bit(m_gameplayReady)
        <<",\"failed\":"<<bit(m_bootstrapFailed)<<",\"state\":\""<<m_bootstrapState<<"\",\"host\":"<<m_bootstrapKey.host
        <<",\"peer\":"<<m_bootstrapPeer<<",\"hostNonce\":"<<m_bootstrapKey.hostNonce<<",\"clientNonce\":"<<m_bootstrapKey.clientNonce
        <<",\"sequence\":"<<m_bootstrapKey.sequence<<",\"generation\":"<<m_bootstrapKey.generation
        <<",\"npcHeld\":"<<npc.held<<",\"npcAdopted\":"<<npc.adopted<<",\"npcReady\":"<<bit(npc.ready)
        <<",\"npcBootstrap\":"<<NpcBootstrapDiagnostics(npc)
        <<",\"playerPhysical\":"<<bit(player.physical)<<",\"equipmentLocal\":"<<bit(player.equipmentLocal)<<",\"equipmentPeer\":"<<bit(player.equipmentPeer)
        <<",\"playerHealth\":"<<bit(player.health)<<",\"localHealthHeld\":"<<bit(health.active)<<",\"localHealthTransferred\":"<<bit(health.transferred)
        <<",\"healthBootstrap\":{\"armed\":"<<bit(health.armed)<<",\"bound\":"<<bit(health.bound)
        <<",\"worldReady\":"<<bit(health.worldReady)<<",\"failed\":"<<bit(health.failed)<<",\"reason\":\""<<health.reason<<"\""
        <<",\"startedAt\":"<<health.startedAt<<",\"boundAt\":"<<health.boundAt<<",\"readyAt\":"<<health.readyAt<<",\"failedAt\":"<<health.failedAt
        <<",\"lastFailure\":{\"recorded\":"<<bit(health.lastFailure.recorded)<<",\"reason\":\""<<health.lastFailure.reason<<"\""
        <<",\"authority\":"<<health.lastFailure.authority<<",\"hostNonce\":"<<health.lastFailure.hostNonce
        <<",\"clientNonce\":"<<health.lastFailure.clientNonce<<",\"sequence\":"<<health.lastFailure.sequence
        <<",\"generation\":"<<health.lastFailure.generation<<",\"id\":"<<health.lastFailure.id
        <<",\"startedAt\":"<<health.lastFailure.startedAt<<",\"boundAt\":"<<health.lastFailure.boundAt
        <<",\"readyAt\":"<<health.lastFailure.readyAt<<",\"failedAt\":"<<health.lastFailure.failedAt<<"}}"
        <<",\"pickups\":"<<PickupChannelJson()<<",\"tools\":"<<ToolChannelJson()<<",\"alien\":"<<AlienChannelJson()<<",\"hiding\":"<<HidingChannelJson()<<",\"hidingKill\":"<<HidingKillChannelJson()<<",\"recovery\":"<<FeatureRecoveryJson()
        // Inline players[0] reads answered with the nearer player (nearer_player.h).
        <<",\"nearerPlayer\":"<<NearerPlayerJson();
    // Twin testbed admission skew (net/admission_skew.h); stage "off" in production.
    const auto& skew=admission_skew::Current();
    out<<",\"skew\":{\"stage\":\""<<admission_skew::StageName(skew.stage)<<"\",\"delayMs\":"<<skew.delayMs
        <<",\"armed\":"<<bit(skew.hold.armed)<<",\"released\":"<<bit(skew.hold.released)
        <<",\"heldMs\":"<<(skew.hold.released?skew.hold.releasedAt-skew.hold.since:skew.hold.armed?GetTickCount()-skew.hold.since:0)
        <<",\"playerHeld\":"<<bit(player.held)<<",\"hidingBaselineRefusals\":"<<admission_skew::CurrentFaults().baselineRefusals
        <<",\"hidingBaselineRefused\":"<<admission_skew::CurrentFaults().baselineRefused<<"}}";
    return out.str();
}

uint8_t Session::JoinClicked() const { return m_joinClicked && GetTickCount64() - m_joinClickedAt < role::Clicked::kSayMs ? m_joinClicked : uint8_t(0); }

void Session::Start()
{
    m_started=false;m_netEnabled=false;
    const Config& cfg = Config::Get();
    // Steam launches us with "+connect_lobby <id>" when someone clicks Join
    // Game. That is an explicit request to play, so it turns networking on
    // regardless of what the INI says.
    m_connectLobby = ParseConnectLobbyFromCommandLine();
    // A relaunched game reconnects to the remembered partner directly; the
    // old lobby died with the old host process (core/relaunch.h).
    if (m_connectLobby && relaunch::SuppressConnectLobby())
    {
        AIMP_WARN("relaunch: ignoring +connect_lobby %llu left on the command line",
                  static_cast<unsigned long long>(m_connectLobby));
        m_connectLobby = 0;
    }

    // UDP pairs instances by ip:port; Steam lobbies and invites play no part.
    const bool udp = cfg.transport == "udp";
    if (udp)
    {
        if (m_connectLobby)
            AIMP_WARN("transport=udp: ignoring the Steam invite to lobby %llu",
                      static_cast<unsigned long long>(m_connectLobby));
        m_connectLobby = 0;
        if (cfg.mode != "off") DeriveUdpPeer(Config::Get());
    }
    else if (cfg.transport != "steam")
        AIMP_WARN("unknown [net] transport '%s' -- using steam", cfg.transport.c_str());

    // Hosting a lobby is itself an intent to play, so it must turn networking
    // on. Without this the host advertises a lobby, publishes its SteamID,
    // accepts a joiner -- and then never reads or sends a single packet,
    // because the default INI says mode = off. The joiner connects to someone
    // who is not listening and nobody appears on either screen.
    const bool wantsLobby = !udp && (cfg.lobbyEnabled || m_connectLobby != 0);
    const bool wantsNet   = (cfg.mode != "off") || m_connectLobby != 0 || wantsLobby;

    if (!wantsNet && !wantsLobby && !cfg.debugFakePeer && !cfg.debugDummy)
    {
        AIMP_INFO("net mode 'off', lobby disabled, no debug peer -- instrumentation only");
        return;
    }

    m_started    = true;
    m_netEnabled = wantsNet;

    // A client plays the host's checkpoint: its own autosaves would overwrite
    // this player's campaign slots with the host's world. Block cloud writes
    // for the whole process; the guard installs once Steam is up (Tick).
    if (cfg.multiplayerAlpha && (cfg.mode == "client" || m_connectLobby))
        save_guard::SetBlocked(true);

    if (m_connectLobby)
        AIMP_INFO("launched from a Steam invite -- will join lobby %llu",
                  static_cast<unsigned long long>(m_connectLobby));
    AIMP_INFO("session starting (net %s, lobby %s)",
              m_netEnabled ? "on" : "off", wantsLobby ? "enabled" : "disabled");
}

void Session::Stop()
{
    MultiplayerReplayStop();ResetGameplayAdmission();NpcPositionChannelReset();
    PlayerChannelReset();LoadChannelReset();m_gameplayReady=false;m_alphaInitialized=false;
    m_started=false;m_netEnabled=false;m_connectLobby=0;m_nextMemberPoll=0;m_lastPeerCount=0;
    AvatarChannelReset();DoorChannelReset();NpcHearingReset();OwnActsReset();DirectorExposureReset();NpcVoiceReset();NpcTensionReset();NpcNativeActionReset();StoryTriggersReset();LiftRidesReset();SceneRelayReset();BeatRelayReset();MovieRelayReset();RewireRelayReset();ContainerDoorsReset();EndingReset();OwnDeathReset();VentAmbushReset();DeviceScreensReset();GiveItemReset();SharedRecordingsReset();DeviceInUseReset();SpectateReset();ObjectiveMirrorReset();WorldActivityReset();NpcAttackPacingReset();m_avatarPeers.clear();
    m_probe.Reset();m_probePeer=0;frame_window::PublishRtt(0);m_latch.Release();m_latchResult=peer_latch::Result::Idle;m_lobbyDropAt=0;
    if (!m_active) return;

    MsgHello bye = {};
    FillHeader(bye.header, MsgType::Bye);
    strncpy(bye.name, Config::Get().playerName.c_str(), sizeof(bye.name) - 1);
    SteamTransport::Get().Broadcast(&bye, sizeof(bye), P2PSend::Reliable);

    AliveBeatStop();ShareStop();
    SteamTransport::Get().Shutdown();
    m_active = false;
}

void Session::SendPose()
{
    const PlayerPose pose = GameState::Get().LocalPose();

    MsgPose msg = {};
    FillHeader(msg.header, MsgType::Pose);
    msg.tick  = ++m_tick;
    msg.x     = pose.position.x;
    msg.y     = pose.position.y;
    msg.z     = pose.position.z;
    msg.yaw   = pose.yaw;
    msg.pitch = pose.pitch;

    // Pose is a continuously-refreshed snapshot: dropping one is cheaper than
    // waiting for a retransmit, so it goes out unreliably.
    m_sent += SteamTransport::Get().Broadcast(&msg, sizeof(msg), P2PSend::UnreliableNoDelay);
}

bool Session::HandleLinkProbe(uint64_t sender, const uint8_t* data, uint32_t size)
{
    if (size != sizeof(MsgProbe)) return false;
    MsgProbe probe;
    std::memcpy(&probe, data, sizeof(probe));
    if (probe.header.magic != kProtocolMagic || probe.header.version != kProtocolVersion ||
        (probe.header.type != static_cast<uint8_t>(MsgType::Probe) && probe.header.type != static_cast<uint8_t>(MsgType::ProbeEcho)))
        return false;
    ++m_recv;
    if (probe.header.type == static_cast<uint8_t>(MsgType::Probe))
    {
        // Answer at once, in the Present that drained it: the echo's delay is
        // the path plus one frame of each instance (frame_window::NetRttMs).
        probe.header.type = static_cast<uint8_t>(MsgType::ProbeEcho);
        probe.echoUs = MonotonicUs();
        probe.echoTick = GetTickCount();
        SteamTransport::Get().Send(sender, &probe, sizeof(probe), P2PSend::UnreliableNoDelay);
        return true;
    }
    if (sender == m_probePeer &&
        m_probe.Echo(probe.sequence, probe.originUs, probe.echoUs, MonotonicUs(), probe.echoTick, GetTickCount()))
        frame_window::PublishRtt(m_probe.MinRttMs());
    return true;
}

void Session::HandlePacket(uint64_t sender, const uint8_t* data, uint32_t size)
{
    // Any packet from the admitted peer proves P2P traffic still flows, whatever
    // the Steam lobby says (net/peer_latch.h).
    AliveBeatHeard(sender);
    if (AliveBeatReceive(sender, data, size)) return;   // before the latch: it says that a process is there, not that a session goes on
    m_latch.Heard(sender, GetTickCount());
    if (HandleLinkProbe(sender, data, size)) return;
    if (ShareReceive(sender, data, size)) { ++m_recv; return; }
    // Ahead of the load barrier: why the partner stops arrives just before its Abort.
    if(FeatureRecoveryReceive(sender,data,size,m_gameplayReady)){++m_recv;return;}
    if(LoadChannelReceive(sender,data,size)){
        ++m_recv;
        if(Config::Get().multiplayerAlpha&&m_bootstrapArmed&&LoadChannelRead().restartRequired)
            {static char why[200];const char* told=FeatureRecoveryPeerReason();std::snprintf(why,sizeof(why),*told?"peer_stopped:%s":"peer_load_barrier_retired_restart_required",told);FailGameplayAdmission(why);}
        return;
    }
    if(HandleGameplayAdmission(sender,data,size))return;
    // Before the ingress gate: a partner may pause during admission (net/pause_sync.h).
    if(pause_sync::IsNotice(data,size)){PauseChannelReceive(sender,data,size,LoadChannelRead().peer);++m_recv;return;}
    const bool alpha=Config::Get().multiplayerAlpha;
    if(HandlePlayerRound(sender,data,size))return;
    if(alpha&&!m_ingressReady)return;
    if(PlayerChannelReceive(sender,data,size)){++m_recv;return;}
    if(std::find(m_avatarPeers.begin(),m_avatarPeers.end(),sender)==m_avatarPeers.end())return;
    if(NpcPositionChannelReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&AlienChannelReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&HidingChannelReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&HidingKillChannelReceive(sender,data,size)){++m_recv;return;}
    // Before the gameplay gate: a host decision sent as the host admits waits in the queue.
    if(alpha&&StoryTriggersReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&LiftRidesReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&SceneRelayReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&BeatRelayReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&MovieRelayReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&ObjectiveMirrorReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&!m_gameplayReady){   // while the players are linked again: only what does not hang on that link
        if(!m_relink)return;
        if(RewireRelayReceive(sender,data,size)||ContainerDoorsReceive(sender,data,size)||EndingReceive(sender,data,size)){++m_recv;return;}
        DoorChannelReceive(sender,data,size);return;}
    if(alpha&&NativeEventChannelReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&NpcHearingReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&OwnActsReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&DirectorExposureReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&NpcVoiceReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&NpcTensionReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&NpcNativeActionReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&PingReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&PlayerKeysReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&PickupChannelReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&ToolChannelReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&AccessChannelReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&RewireRelayReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&ContainerDoorsReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&EndingReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&OwnDeathReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&DeviceScreensReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&VentAmbushReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&DeviceInUseReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&GiveItemReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&SharedRecordingsReceive(sender,data,size)){++m_recv;return;}
    if(alpha&&SpectateReceive(sender,data,size)){++m_recv;return;}
    if(DoorChannelReceive(sender,data,size))return;
    if (size < sizeof(MsgHeader)) return;

    MsgHeader header;
    std::memcpy(&header, data, sizeof(header));
    if (header.magic != kProtocolMagic)
        return; // not ours
    if (header.version != kProtocolVersion)
    {
        AIMP_WARN("peer %llu speaks protocol v%u, we speak v%u -- ignoring",
                  static_cast<unsigned long long>(sender), header.version, kProtocolVersion);
        return;
    }

    switch (static_cast<MsgType>(header.type))
    {
    case MsgType::Hello:
    {
        if (size != sizeof(MsgHello)) return;
        MsgHello hello;
        std::memcpy(&hello, data, sizeof(hello));
        hello.name[sizeof(hello.name) - 1] = '\0';
        AIMP_INFO("peer %llu said hello: '%s'",
                  static_cast<unsigned long long>(sender), hello.name);
        PlayerPose empty;
        GameState::Get().UpsertRemote(sender, hello.name, empty, NowSeconds(), false);
        break;
    }
    case MsgType::Pose:
    {
        if (size != sizeof(MsgPose)) return;
        MsgPose pose;
        std::memcpy(&pose, data, sizeof(pose));

        PlayerPose p;
        p.position = glm::vec3(pose.x, pose.y, pose.z);
        p.yaw      = pose.yaw;
        p.pitch    = pose.pitch;
        p.tick     = pose.tick;
        GameState::Get().UpsertRemote(sender, nullptr, p, NowSeconds());
        break;
    }
    case MsgType::Bye:
        AIMP_INFO("peer %llu disconnected", static_cast<unsigned long long>(sender));
        if (sender == m_latch.peer) m_latch.Release();   // a deliberate leave is never covered
        GameState::Get().RemoveRemote(sender);
        AvatarChannelRemove(sender);
        NpcPositionChannelRemove(sender);
        PlayerChannelRemove(sender);LoadChannelRemove(sender);
        break;
    case MsgType::AvatarHello:
    case MsgType::AvatarChunk:
        AvatarChannelReceive(sender,data,size);
        break;
    default:
        break;
    }
    ++m_recv;
}

void Session::ApplyPeerLatch(uint64_t& authority, uint32_t now)
{
    const Config& cfg = Config::Get();
    const auto load = LoadChannelRead();
    bool sound = m_lobbySound;
    // Twin testbed only ([debug] lobby_drop_ms): the UDP link has no lobby, so
    // simulate one losing the pair 2 s after gameplay admission.
    // It ends when the host has given its partner up: a new one is in the lobby again.
    if (twin::Active() && cfg.debugLobbyDropMs > 0 && (m_gameplayReady || m_lobbyDropAt) && !load.suspensions)
    {
        if (!m_lobbyDropAt)
        {
            m_lobbyDropAt = now + 2000;
            AIMP_WARN("twin lobby drop: the peer leaves this endpoint's membership view in 2 s for %d ms "
                      "([debug] lobby_drop_ms)", cfg.debugLobbyDropMs);
        }
        const int32_t into = static_cast<int32_t>(now - m_lobbyDropAt);
        if (into >= 0 && into < cfg.debugLobbyDropMs)
        {
            m_avatarPeers.clear(); sound = true;
            if (cfg.mode != "host") authority = 0;   // a client also loses the lobby's host key
        }
    }
    // Its partner is gone and what it left is retired: the next one, the same player too, is latched again (it never was until 0.10.39, and
    // the first lobby hiccup after a rejoin ended the pair at once).
    if (m_latchRearms != load.rearms) { m_latchRearms = load.rearms; m_latch.Forget(); }
    const bool hosts = HostsThisGame();
    const uint32_t left = hosts && sound ? static_cast<uint32_t>(cfg.leftPartnerS) * 1000 : session_timeouts::kPeerSilenceMs;
    if (!load.enabled || load.restartRequired)
    {
        if (m_latch.Armed()) m_latch.Release();
    }
    else if (load.host && load.peer && load.received && (!hosts || load.clientNonce))
    {
        const bool armed = m_latch.Armed();
        m_latch.Arm(load.peer, load.host, now);
        if (!armed && m_latch.Armed())
            AIMP_INFO("session: admitted pair latched (peer %llu, host %llu): from now on a Steam lobby loss does not "
                      "end the session while the peer's P2P traffic flows (only %u ms of silence does, %u ms once Steam says the peer left)",
                      static_cast<unsigned long long>(load.peer), static_cast<unsigned long long>(load.host),
                      session_timeouts::kPeerSilenceMs, hosts ? static_cast<uint32_t>(cfg.leftPartnerS) * 1000 : session_timeouts::kPeerSilenceMs);
    }
    const auto peer = m_latch.peer, host = m_latch.host;
    const auto heardAgo = now - m_latch.lastHeard, coveredSince = m_latch.coveredSince;
    const auto result = m_latch.Apply(m_avatarPeers, authority, now, hosts && sound, left);
    if (result == m_latchResult) return;
    switch (result)
    {
    case peer_latch::Result::Covered:
        AIMP_WARN("session: the Steam lobby no longer shows the admitted pair (peer %llu, host %llu); continuing on P2P "
                  "(peer last heard %u ms ago; the session ends only after %u ms of silence)",
                  static_cast<unsigned long long>(peer), static_cast<unsigned long long>(host), heardAgo, left);
        break;
    case peer_latch::Result::Present:
        if (m_latchResult == peer_latch::Result::Covered)
            AIMP_INFO("session: the lobby shows the admitted pair again after %u ms", now - coveredSince);
        break;
    case peer_latch::Result::Different:
        AIMP_WARN("session: the lobby shows a member or host other than the admitted pair (peer %llu, host %llu); "
                  "that is never covered", static_cast<unsigned long long>(peer), static_cast<unsigned long long>(host));
        break;
    case peer_latch::Result::Silent:
        AIMP_WARN("session: admitted peer %llu is gone from the lobby and silent for %u ms; the session ends as a lost peer",
                  static_cast<unsigned long long>(peer), heardAgo);
        break;
    case peer_latch::Result::Idle:
        break;
    }
    m_latchResult = result;
}

void Session::TickLink(uint32_t now)
{
    // The one admitted peer: the membership view (after the latch), else the
    // transport's only peer.
    const auto& transportPeers = SteamTransport::Get().Peers();
    uint64_t peer = m_avatarPeers.size() == 1 ? m_avatarPeers[0] : 0;
    if (!peer && transportPeers.size() == 1) peer = transportPeers[0];
    if (peer != m_probePeer)
    {
        m_probe.Reset();
        m_probePeer = peer;
        frame_window::PublishRtt(0);
        m_nextProbe = now;
        m_linkStatsAt = 0;
    }
    if (!peer) return;
    if (static_cast<int32_t>(now - m_nextProbe) >= 0)
    {
        m_nextProbe = now + link_probe::kIntervalMs;
        MsgProbe probe = {};
        FillHeader(probe.header, MsgType::Probe);
        probe.sequence = m_probe.Next();
        probe.originUs = MonotonicUs();
        SteamTransport::Get().Send(peer, &probe, sizeof(probe), P2PSend::UnreliableNoDelay);
    }
    const int interval = Config::Get().linkStatsS;
    if (interval <= 0) return;
    if (!m_linkStatsAt)
    {
        // The first interval starts here: take the traffic baseline.
        const auto& c = SteamTransport::Get().Counters();
        m_linkSentMsgs = c.sentMessages; m_linkSentBytes = c.sentBytes; m_linkSendFailures = c.sendFailures;
        m_linkRecvMsgs = c.receivedMessages; m_linkRecvBytes = c.receivedBytes;
        m_linkStatsAt = now; m_nextLinkStats = now + static_cast<uint32_t>(interval) * 1000;
        return;
    }
    if (static_cast<int32_t>(now - m_nextLinkStats) < 0) return;
    LogLinkStats(now);
    m_nextLinkStats = now + static_cast<uint32_t>(interval) * 1000;
}

// One line per interval for the two-PC test: what
// Steam says of the P2P session, the probe's round trip and the clocks' offset
// and drift, how far the receivers' clocks re-anchored, traffic both ways, and
// whether the lobby latch is covering.
void Session::LogLinkStats(uint32_t now)
{
    const auto& tp = SteamTransport::Get();
    const double seconds = (std::max)(1u, now - m_linkStatsAt) / 1000.0;
    const auto& c = tp.Counters();
    const uint64_t sentMsgs = c.sentMessages - m_linkSentMsgs, sentBytes = c.sentBytes - m_linkSentBytes;
    const uint64_t failures = c.sendFailures - m_linkSendFailures;
    const uint64_t recvMsgs = c.receivedMessages - m_linkRecvMsgs, recvBytes = c.receivedBytes - m_linkRecvBytes;
    m_linkSentMsgs = c.sentMessages; m_linkSentBytes = c.sentBytes; m_linkSendFailures = c.sendFailures;
    m_linkRecvMsgs = c.receivedMessages; m_linkRecvBytes = c.receivedBytes;
    m_linkStatsAt = now;

    char state[200];
    const auto s = tp.QuerySessionState(m_probePeer);
    if (!s.valid)
        _snprintf_s(state, sizeof(state), _TRUNCATE, "%s: no session state", tp.UsingUdp() ? "udp" : "steam");
    else if (s.udp)
        _snprintf_s(state, sizeof(state), _TRUNCATE, "udp alive=%d rtt=%ums rtx=%llu queued=%dB",
                    s.connectionActive, s.rttMs, s.retransmits, s.bytesQueued);
    else
        _snprintf_s(state, sizeof(state), _TRUNCATE, "steam %s active=%d connecting=%d queued=%dB/%dpkt error=%u (%s)",
                    s.usingRelay ? "RELAY" : "direct", s.connectionActive, s.connecting, s.bytesQueued, s.packetsQueued,
                    s.error, s.errorText);

    char probe[260];
    if (!m_probe.Valid())
        _snprintf_s(probe, sizeof(probe), _TRUNCATE, "rtt unmeasured (%u probes, no echo; an older build?)", m_probe.sent);
    else
    {
        char drift[96] = "drift: needs a minute";
        int64_t moved = 0; uint64_t span = 0; double ppm = 0;
        if (m_probe.DriftPpm(ppm) && m_probe.Drift(moved, span))
            _snprintf_s(drift, sizeof(drift), _TRUNCATE, "drift %+.1f ms in %.0f s = %+.0f ppm",
                        moved / 1000.0, span / 1e6, ppm);
        // Peer t= (GetTickCount, every aimp.log line) minus ours: maps the
        // peer's log onto ours. Minus a receiver's clock anchor it is the
        // one-way delay that receiver assumed away.
        _snprintf_s(probe, sizeof(probe), _TRUNCATE,
                    "rtt %ums (least of %u; smoothed %u, max %u, jitter %u; %u/%u echoed) net %ums | peer t %+ld ms, %s",
                    m_probe.MinRttMs(), m_probe.count, m_probe.SmoothedRttMs(), (m_probe.maxRttUs + 999) / 1000,
                    m_probe.JitterMs(), m_probe.echoes, m_probe.sent, frame_window::NetRttMs(),
                    static_cast<long>(m_probe.TickOffsetMs()), drift);
        m_probe.maxRttUs = 0;
    }

    const auto player = PlayerChannelClockRead();
    const auto npc = NpcReplicaNativeRead();
    char oneWay[96] = "";
    if (m_probe.TickOffsetValid() && (player.ready || npc.timelineReady))
        _snprintf_s(oneWay, sizeof(oneWay), _TRUNCATE, " (one-way: player %s%ld ms, npc %s%ld ms)",
                    player.ready ? "" : "n/a ", player.ready ? static_cast<long>(m_probe.TickOffsetMs() - player.anchorOffset) : 0L,
                    npc.timelineReady ? "" : "n/a ", npc.timelineReady ? static_cast<long>(m_probe.TickOffsetMs() - npc.timelineOffset) : 0L);
    std::string split = "not measured";
    if (frame_cost::Measured()) { uint32_t counted = 0; const auto times = frame_cost::Clock().TakeWindow(counted); split = frame_cost::Text(times, counted); }
    const uint32_t framesHere = frame_window::Local().counted.exchange(0), longestHere = frame_window::Local().longest.exchange(0);
    AIMP_INFO("frames: here %.1f ms on average, %u ms at most; the friend's about %u ms at most lately | %s",
              framesHere ? seconds * 1000 / framesHere : 0.0, longestHere, frame_window::PeerFrameMs(), split.c_str());
    // Of the poses drawn of near, moving NPCs: how many stood still because the next one had not come. 24 % until 0.10.20, 1.3 % since.
    static uint32_t drawnBefore = 0, waitedBefore = 0;
    uint32_t drawn = 0, waited = 0; NpcPoseDrawn(drawn, waited);
    const uint32_t poses = drawn - drawnBefore, stood = waited - waitedBefore; drawnBefore = drawn; waitedBefore = waited;
    AIMP_INFO("shown late: the partner %u ms, NPCs %u ms; near NPCs: %u poses drawn, %.1f %% stood still", CopyDriveRead().delayMs, NpcReplicaNativeDelayMs(),
              poses, poses ? 100.0 * stood / poses : 0.0);
    AIMP_INFO("link: peer %llu %s | %s | tx %.0f msg/s %.1f KB/s, %llu refused; rx %.0f msg/s %.1f KB/s | "
              "re-anchors: player %u later (%u ms), npc %u slews (%u ms) %u jumps%s | lobby latch %s",
              static_cast<unsigned long long>(m_probePeer), state, probe,
              sentMsgs / seconds, sentBytes / 1024.0 / seconds, static_cast<unsigned long long>(failures),
              recvMsgs / seconds, recvBytes / 1024.0 / seconds,
              player.later, player.laterMs, npc.timelineSlews, npc.timelineSlewedMs, npc.timelineJumps, oneWay,
              !m_latch.Armed() ? "idle" : m_latch.covering ? "COVERING" : "armed");
}

void Session::Tick()
{
    frame_cost::Scope cost(frame_cost::Part::Other);
    // Co-op pause ([net] pause_sync, net/pause_sync.h): first, so this frame's deadlines
    // already see the frozen (or thawed) session clock. Runs before every early return:
    // a clock frozen for a session that then ended must thaw.
    {const auto load=LoadChannelRead();
     PauseChannelTick(load.enabled&&load.hostNonce&&load.clientNonce&&!load.restartRequired&&!load.suspended,load.peer);
     LoadWaitTick(m_gameplayReady);
     // One load (or carry): the partner's body is there half a second before everything of it is; that is what the picture waits for.
     ArrivalCoverTick(LoadChannelArrival(m_gameplayReady||(load.transitionCycle&&load.gameplayReady&&PlayerChannelAdmissionRead().physical)));
     LoadingScreenShort(Config::Get().shortLoadingScreen&&load.enabled&&load.host&&load.peer);
     BeatRelayHoldDice(LoadChannelHoldsDice(BeatRelayHostDecides()));
     // Both ways: the host's too, while a friend it has heard of lately (its beat counts) is not in yet. A friend's covered picture
     // does not wait two minutes for a game that no longer exists.
     const bool coming=load.enabled&&load.host&&load.peer&&!load.restartRequired&&!m_gameplayReady;
     AliveBeatTo(!coming?0:!HostsThisGame()?load.host:AliveBeatHeardLately(load.peer)?load.peer:0);}
    // One call per Present: the local frame clock behind every frame-derived
    // freshness window (net/frame_window.h). While paused the session clock stands
    // still, so a paused frame adds nothing (Recent ignores 0 ms).
    frame_window::RecordLocalFrame(GetTickCount());
    const double now = NowSeconds();
    StatusConsole::Get().Update(now);
    // Before every early return below: a terminal session relaunches itself.
    relaunch::Tick();
    // For aimp-crash.txt: which part of the session ran last, on which thread.
    struct PhaseScope {PhaseScope(){crash_record::g_phaseThread=GetCurrentThreadId();crash_record::Phase("session: start of its tick");}~PhaseScope(){crash_record::Phase("between two session ticks (the game's own code, or a hook)");}} phaseScope;
    TickSessionGuards();
    ConfigureAdmissionSkew();
    const auto combined=MultiplayerReplayRead();
    // Only this pending source transaction may hold its own exact provisional
    // Alien gate while waiting for the native actor phase. Every other owner
    // must still be idle; load/network retirement never takes this exception.
    MultiplayerReplayLocalTick(combined.pending?NativeOwnersIdle(false,combined.sourceAdmission,NpcPositionReplayBootstrapActive()):false,m_netEnabled);
    cost.To(frame_cost::Part::Players);
    PlayerChannelLocalTick();
    cost.To(frame_cost::Part::Npcs);
    AlienChannelLocalTick();
    cost.To(frame_cost::Part::World);
    HidingChannelLocalTick();
    HidingKillChannelLocalTick();
    WorldChannelLocalTick();
    // +connect_lobby can enable networking even with an offline INI. Revoke
    // local synthetic door authority before it can queue native work.
    if(m_netEnabled&&DoorChannelRead().replayActive)DoorChannelReset();
    cost.To(frame_cost::Part::Doors);
    DoorChannelLocalTick();
    cost.To(frame_cost::Part::Other);
    if(LoadChannelRead().replayActive){
        const auto native=FullPlayerRemoteGetSnapshot();
        LoadChannelLocalTick(NativeOwnersIdle(false),native.restartRequired||native.constructionAttempted,m_netEnabled);
    }

    if (!m_started) {NpcPositionChannelTick(0,nullptr,0);return;}

    // Steam is initialised by the game, not by us, so the interface may not be
    // available for the first few frames. Retry once a second until it is.
    const Config& cfg = Config::Get();
    const bool udp = cfg.transport == "udp";   // no Steam lobby at all

    // A synthetic peer walking a 3 m circle around the local player, updated at
    // the same rate a real one would be. It exercises the whole remote path --
    // state, interpolation, rendering -- without needing a second machine, so
    // it deliberately runs before the Steam-initialisation gate below.
    if (cfg.debugFakePeer && GameState::Get().CameraValid() && now >= m_nextFakeUpdate)
    {
        m_nextFakeUpdate = now + 1.0 / (cfg.sendRateHz > 0 ? cfg.sendRateHz : 20);

        const PlayerPose local = GameState::Get().LocalPose();
        const float angle = static_cast<float>(now) * 0.6f;

        PlayerPose ghost;
        ghost.position = local.position + glm::vec3(std::cos(angle) * 3.0f, 0.0f,
                                                    std::sin(angle) * 3.0f);
        ghost.yaw   = angle + 1.5707963f;   // face along the direction of travel
        ghost.pitch = 0.0f;
        ghost.tick  = ++m_tick;
        GameState::Get().UpsertSynthetic(1, "ghost", ghost, now);
    }

    if (!cfg.debugFakePeer) GameState::Get().RemoveSynthetic(1);
    if (!cfg.debugDummy) GameState::Get().RemoveSynthetic(2);

    // Put the render-only dummy to the side, clear of the engine spawn target.
    // Placed every tick so it tracks the camera if it moves, but it does not
    // wander -- the point is to hold still and be looked at.
    if (cfg.debugDummy && GameState::Get().CameraValid())
    {
        const PlayerPose local = GameState::Get().LocalPose();
        const glm::vec3 fwd{ std::sin(local.yaw), 0.0f, std::cos(local.yaw) };
        const glm::vec3 right{ std::cos(local.yaw), 0.0f, -std::sin(local.yaw) };

        PlayerPose dummy;
        // Same eye height as the viewer, so the model stands on the same floor.
        dummy.position = local.position + fwd * cfg.dummyDistance + right * cfg.dummySideOffset;
        dummy.yaw      = local.yaw + 3.14159265f;   // turn to face the camera
        dummy.pitch    = 0.0f;
        dummy.tick     = ++m_tick;
        GameState::Get().UpsertSynthetic(2, "dummy", dummy, now);
    }

    if (!m_active)
    {
        if (now - m_lastRetry < 1.0) return;
        m_lastRetry = now;

        // Steam is brought up by the game, not by us, so the interfaces are
        // not available for the first few frames. Retry once a second.
        if (save_guard::Blocked()) save_guard::Install();
        // Twin testbed only: the Steam-like [twin] link_* profile for the UDP
        // link (net/link_profile.h). Never set in a shipped install.
        if (twin::Active()) SteamTransport::Get().SetLinkProfile(twin::LinkProfileSettings());
        if (!SteamTransport::Get().Init()) return;
        if (!udp) SteamLobby::Get().ListenForJoin();

        if (!udp && (cfg.lobbyEnabled || m_connectLobby) && SteamLobby::Get().Init())
        {
            if (m_connectLobby)
            {
                // Joining someone else's session -- do not also create our own.
                SteamLobby::Get().Join(m_connectLobby);
            }
            else
            {
                SteamLobby::Get().Create(ParseLobbyType(cfg.lobbyType), cfg.lobbyMaxMembers);
                if (cfg.inviteSteamId)
                    SteamLobby::Get().Invite(cfg.inviteSteamId);
            }
        }

        if (m_netEnabled)
        {
            if (cfg.peerSteamId)
                SteamTransport::Get().AddPeer(cfg.peerSteamId);

            MsgHello hello = {};
            FillHeader(hello.header, MsgType::Hello);
            strncpy(hello.name, cfg.playerName.c_str(), sizeof(hello.name) - 1);
            SteamTransport::Get().Broadcast(&hello, sizeof(hello), P2PSend::Reliable);
        }

        m_active = true;
        AIMP_INFO("session active: self=%llu peers=%zu",
                  static_cast<unsigned long long>(SteamTransport::Get().SelfSteamId()),
                  SteamTransport::Get().Peers().size());
    }

    // Drives pending CreateLobby / JoinLobby calls to completion.
    if (!udp) SteamLobby::Get().Tick(now);

    // Sweep lobby membership so a HOST discovers who has joined.
    //
    // This is not redundant with the join-side discovery below. Steam holds
    // packets from a peer we have not accepted -- they are never delivered --
    // so a host cannot learn a joiner exists merely by listening for them.
    // The lobby member list is the only place the joiner's SteamID appears,
    // and AddPeer accepts the session, which is what finally lets traffic flow
    // in BOTH directions.
    // Join Game while this game runs: the player is told what to do, nothing is ended.
    if (const uint64_t lobby = SteamLobby::TakeJoinRequest())
    {
        const auto say = role::Clicked::What(lobby, lobby == SteamLobby::Get().LobbyId(), m_gameplayReady);
        m_joinClicked = static_cast<uint8_t>(say); m_joinClickedAt = GetTickCount64();
        AIMP_INFO("session: Join Game was clicked for lobby %llu while this game runs (%s)", static_cast<unsigned long long>(lobby),
                  say == role::Clicked::Say::Nothing ? "the one it is in" : say == role::Clicked::Say::HasCompany ? "a partner is here: it goes on" : "told to close the game first");
    }
    if (now >= m_nextMemberPoll)
    {
        m_nextMemberPoll = now + 1.0;
        // UDP has no lobby. Without an explicit udp_peer, the peers that
        // completed the link hello stand in for lobby members, so a host need
        // not know its client's port; with one, only that peer is admitted.
        m_lobbySound=false;
        if (!udp) m_memberView=SteamLobby::Get().Members(&m_lobbySound);
        else if (!cfg.peerSteamId) m_memberView=SteamTransport::Get().Peers();
        else m_memberView.clear();
        if(cfg.peerSteamId && std::find(m_memberView.begin(),m_memberView.end(),cfg.peerSteamId)==m_memberView.end())
            m_memberView.push_back(cfg.peerSteamId);
        for (uint64_t member : m_memberView)
            SteamTransport::Get().AddPeer(member);   // idempotent
    }

    m_avatarPeers=m_memberView;

    // Joining a lobby tells us the host's SteamID without anyone typing it
    // into a config file. Open a P2P session to them and announce ourselves.
    if (const uint64_t host = udp ? 0 : SteamLobby::Get().DiscoveredHost())
    {
        SteamLobby::Get().ClearDiscoveredHost();
        if (host != SteamTransport::Get().SelfSteamId())
        {
            SteamTransport::Get().AddPeer(host);

            MsgHello hello = {};
            FillHeader(hello.header, MsgType::Hello);
            strncpy(hello.name, cfg.playerName.c_str(), sizeof(hello.name) - 1);
            SteamTransport::Get().Broadcast(&hello, sizeof(hello), P2PSend::Reliable);

            m_netEnabled = true;
            AIMP_INFO("connected to host %llu via lobby discovery",
                      static_cast<unsigned long long>(host));
        }
    }

    if (!m_netEnabled) return;
    const char* hostText=udp?nullptr:SteamLobby::Get().GetData("host");
    char* hostEnd=nullptr;const auto doorHost=hostText&&*hostText?_strtoui64(hostText,&hostEnd,10):0;
    uint64_t authority=hostEnd&&!*hostEnd?doorHost:
        cfg.mode=="host"?SteamTransport::Get().SelfSteamId():cfg.mode=="client"?cfg.peerSteamId:0;
    // After admission the pair no longer depends on the Steam lobby: a lobby
    // drop is covered while the peer's P2P traffic flows (net/peer_latch.h).
    ApplyPeerLatch(authority,GetTickCount());
    // Link probe (round trip for the reliable windows) and the "link:" line.
    TickLink(GetTickCount());
    {const auto load=LoadChannelRead();
     LevelWarmTick(m_gameplayReady);ShareTick(m_gameplayReady&&load.gameplayReady&&!load.transitioning&&!load.suspended&&!load.restartRequired?m_bootstrapPeer:0,HostsThisGame(),
         m_probe.lastRttUs/1000,m_probe.MinRttMs());}
    const auto peers=static_cast<unsigned>(m_avatarPeers.size());
    // Nothing of a session begins before the game has its own files (game/own_profile.h): the save slot is chosen from that list, and what is written later must have been read.
    if(cfg.multiplayerAlpha&&!m_alphaInitialized&&!OwnProfileBeforeFirstLoad())return;
    if(cfg.multiplayerAlpha&&!m_alphaInitialized){
        ResetGameplayAdmission();AvatarChannelReset();NpcPositionChannelEnable(false);DoorChannelReset();NpcHearingReset();OwnActsReset();DirectorExposureReset();NpcVoiceReset();NpcTensionReset();NpcNativeActionReset();StoryTriggersReset();LiftRidesReset();SceneRelayReset();BeatRelayReset();MovieRelayReset();RewireRelayReset();ContainerDoorsReset();EndingReset();OwnDeathReset();VentAmbushReset();DeviceScreensReset();GiveItemReset();SharedRecordingsReset();DeviceInUseReset();SpectateReset();ObjectiveMirrorReset();WorldActivityReset();NpcAttackPacingReset();PlayerChannelReset();
        LoadChannelSetStoppingNote(&FeatureRecoverySendStopping);
        const auto result=LoadChannelEnable(true);AIMP_INFO("multiplayer alpha: %s",result);m_alphaInitialized=true;
        DoorCancelPending();AuthoredAlienCancelObservation();PlayerTeleportCancel();NpcIdleStop();NpcLiveStop();NpcTargetCancel();NpcDuelCancel();GamepadDemoStop();m_nextLoadArm=now+1;
    }else if(!cfg.multiplayerAlpha&&m_alphaInitialized){
        ResetGameplayAdmission();NpcPositionChannelEnable(false);PlayerChannelReset();LoadChannelReset();AvatarChannelReset();DoorChannelReset();NpcHearingReset();OwnActsReset();DirectorExposureReset();NpcVoiceReset();NpcTensionReset();NpcNativeActionReset();StoryTriggersReset();LiftRidesReset();SceneRelayReset();BeatRelayReset();MovieRelayReset();RewireRelayReset();ContainerDoorsReset();EndingReset();OwnDeathReset();VentAmbushReset();DeviceScreensReset();GiveItemReset();SharedRecordingsReset();DeviceInUseReset();SpectateReset();ObjectiveMirrorReset();WorldActivityReset();NpcAttackPacingReset();DoorCancelPending();
        m_alphaInitialized=false;m_gameplayReady=false;
    }
    // A dead copy (the client's death) decides how a failing session ends
    // (load_channel.cpp HostCanSuspend; [net] death_rejoin). Before the poll:
    // the dying client's Abort may be among the packets.
    // The host's own death (its player at health 0 beside the copy, or its native
    // death report) is never a rejoin: both games restart.
    if(cfg.multiplayerAlpha){const auto copy=FullPlayerRemoteGetSnapshot();
        if(copy.restartRequired&&(!std::strcmp(copy.reason,"player_death_restart_required")||
           !std::strcmp(copy.reason,"sealed_dead_native_destroy_dispatched")))LoadChannelNotePeerDeath();
        if(copy.localDied||FullPlayerLocalDeathSeen())LoadChannelNoteLocalDeath();}
    // Drain BEFORE any channel judges peer silence: after a local stall the
    // peer's traffic is already queued (4 MB socket buffer), and the stalled
    // instance must not blame the peer for its own stall. Placed after channel
    // (re)initialization above so a first-tick packet meets armed channels.
    // The Poll at the end of Tick stays; reliable sends pump immediately.
    cost.To(frame_cost::Part::Network);
    for (const ReceivedPacket& pkt : SteamTransport::Get().Poll())
        HandlePacket(pkt.sender, pkt.data.data(), static_cast<uint32_t>(pkt.data.size()));
    cost.To(frame_cost::Part::Other);
    if(cfg.multiplayerAlpha&&NpcPositionChannelRead().failed&&!m_gameplayReady&&!LoadChannelRead().suspended){
        // During an admission the NPCs are left out of it and come up again later (it used to end the attempt); without one the channel
        // is simply reset, once its last Aborts have gone out.
        const char* why=NpcPositionChannelRead().state;
        if(m_bootstrapArmed&&!m_bootstrapFailed&&m_ingressReady&&!m_npcOut)LeaveOut(feature_recovery::Feature::Npc,why?why:"npc_channel_failed");
        else if(NpcPositionChannelAbortsPending())NpcPositionChannelTick(authority,m_avatarPeers.data(),peers);
        else NpcPositionChannelEnable(false);
    }
    if(cfg.multiplayerAlpha){
        const bool terminalHealth=PlayerChannelDrainTerminalHealth(authority);
        const bool terminalKill=HidingKillChannelDrainTerminal();
        const bool terminalAlien=AlienChannelDrainTerminal(authority);
        if(terminalHealth||terminalKill||terminalAlien){
            ToolChannelReset();AccessChannelReset();PickupChannelReset();NativeEventChannelReset();
            // Player death closes ordinary input immediately. Preserve only
            // the final health/outcome exchange before the load barrier's
            // restart requirement revokes the admitted wire epoch.
            if(m_gameplayReady){m_gameplayReady=false;FullPlayerBootstrapInputBegin(CharacterSpawnGeneration());}
            FullPlayerRemoteSetGameplayReady(false);m_nativeReady=false;m_bootstrapState="draining_terminal_health_and_actions";
            NpcPositionChannelTick(authority,m_avatarPeers.data(),peers);
        }else{
            if(!LoadChannelRead().enabled&&!LoadChannelRead().restartRequired&&now>=m_nextLoadArm){m_nextLoadArm=now+1;LoadChannelEnable(true);}
            const auto native=FullPlayerRemoteGetSnapshot();
            const auto npcNative=NpcReplicaNativeRead();
            const bool consumers=FullPlayerCopyInstall()&&npcNative.available&&npcNative.headingAvailable&&npcNative.movingHeadingAvailable&&
                NpcLifecycleNativeAvailable()&&NpcPoseAvailable()&&NpcPairedNativeAvailable()&&NpcPairedNativeAlienAvailable()&&NativeHealthSyncRead().available&&
                PickupNativeAvailable()&&ToolNativeAvailable()&&AlienReplicaNativeAvailable()&&AlienPerceptionRead().available&&PlayerHidingNativeRead().installed&&PlayerHidingKillNativeRead().available&&FullPlayerThrownAvailable()&&FullPlayerExplosionAvailable();
            const char* busy=consumers?NativeOwnersBusy(m_ingressReady):"native_hooks";
            if(!*busy&&TwinDrainHolds(LoadChannelRead()))busy="twin_drain_hold";
            const bool waived=TickPartnerRest(busy);const bool idle=!*busy||waived;
            TickDrain(waived?"":busy);
            // A copy that just died must first drain its terminal health (the
            // seal its native destroy needs): its death can become visible
            // between the drain call above and this tick. Retiring the peer
            // before that would leave the dead body undestroyable on a host
            // that keeps its world,
            // and ends a 0.9.6 death session without its final health exchange
            // (every attack/alien-kill step).
            const bool deathPending=native.restartRequired&&!std::strcmp(native.reason,"player_death_restart_required")&&
                m_ingressReady&&!PlayerChannelTerminalSettled();
            // Once per suspension (a host retiring the copy logs this every tick until it is retired).
            static uint32_t restartLoggedFor=UINT32_MAX;
            const auto loadNow=LoadChannelRead();
            // The copy that goes for a new own player (TickPlayerRound) is no matter of the load barrier.
            const bool roundRetires=m_relink&&!std::strcmp(native.reason,"peer_retired_restart_required");
            // Said once per change: before a suspension this stood here for every frame.
            static char restartSaid[64]{};
            if(!native.restartRequired||deathPending||roundRetires||loadNow.restartRequired)restartSaid[0]=0;
            else if(restartLoggedFor!=loadNow.suspensions||std::strncmp(restartSaid,native.reason,sizeof restartSaid-1)){
                restartLoggedFor=loadNow.suspensions;std::snprintf(restartSaid,sizeof restartSaid,"%s",native.reason);
                AIMP_INFO("multiplayer: copy restart reaches the load barrier: reason=%s ingress=%d settled=%d terminal=%s",
                    native.reason,m_ingressReady,PlayerChannelTerminalSettled(),PlayerChannelTerminalState());}
            if(loadNow.suspended){const char* copy=FullPlayerCopyRetireBlocker();
                LoadChannelNoteRetirement(*busy?busy:copy,loadNow.suspendedMs>=joinable::kNeedsLoadMs&&FullPlayerCopyRestRead()==FullPlayerCopyRest::Retiring);}
            SayWhoWaits();TickHeldNpcs();
            {   // A change of level or of clothes waits until everything of the partner is put away: say what keeps it, every 5 s.
                static uint32_t since=0,said=0;const uint32_t at=GetTickCount();
                if(!loadNow.transitioning||idle)since=said=0;
                else if(!since)since=said=at?at:1;
                else if(int32_t(at-said)>=5000){said=at;const char* why=!consumers?"native_hooks":busy;
                    AIMP_WARN("multiplayer load: the change has waited %u s for %s%s",unsigned(at-since)/1000,*why?why:"nothing",native.restartRequired?" (the copy asks for a restart)":"");}
            }
            LoadChannelTick(authority,m_avatarPeers.data(),peers,idle,native.restartRequired&&!deathPending&&!(roundRetires&&!loadNow.transitioning));
            const auto load=LoadChannelRead();const bool ready=load.gameplayReady;
            if(load.transitioning&&!load.restartRequired){
                if(!m_transitionRetired){m_transitionRetired=true;RetireForLevelTransition();}
            }else m_transitionRetired=false;
            if(!m_bootstrapFailed&&(load.restartRequired||(!ready&&m_ingressReady))){
                FailGameplayAdmission("load_barrier_retired_restart_required");
            }
            if(ready&&!m_ingressReady&&!m_bootstrapFailed){
                if(!m_bootstrapArmed||CharacterSpawnGeneration()!=m_bootstrapKey.generation||
                   load.host!=m_bootstrapKey.host||authority!=m_bootstrapKey.host||load.hostNonce!=m_bootstrapKey.hostNonce||
                   load.clientNonce!=m_bootstrapKey.clientNonce||load.sequence!=m_bootstrapKey.sequence||load.generation!=m_bootstrapKey.generation){
                    FailGameplayAdmission("load_ready_without_exact_bootstrap");
                }else if(!admission_skew::Gate(admission_skew::Stage::Ingress,true,load.hostNonce^load.clientNonce^load.sequence,GetTickCount())){
                    // Twin testbed only (net/admission_skew.h): connected ingress
                    // opens late on this endpoint; peer traffic meanwhile is dropped.
                    m_bootstrapState="twin_admission_skew_ingress_hold";
                }else if(!CheckpointWorldReady(CharacterSpawnGeneration())&&
                         (m_worldSettleSince?uint32_t(GetTickCount()-m_worldSettleSince):0u)<kWorldSettleMs){
                    // A mission-start checkpoint (MSSV04: M07's MissionLoadedin
                    // creates its last Joe ~6.6 s after the others) can add NPCs
                    // after the load barrier's world receipt. Wait, bounded, for
                    // the roster to hold still again instead of refusing the
                    // receipt; neither bootstrap has started its post-load
                    // deadline yet (BootstrapLoadTimeoutMs covers this wait).
                    // Never ahead of the clock: "|1" made it 1 ms late on an even tick, the next frame within the same tick (90 fps and more) then
                    // read 4294967295 ms of waiting and refused the friend (live_replay).
                    if(!m_worldSettleSince){const uint32_t at=GetTickCount();m_worldSettleSince=at?at:1;}
                    m_bootstrapState="waiting_for_world_roster_to_settle";
                }else{
                    if(m_worldSettleSince){
                        AIMP_INFO("multiplayer gameplay: world roster settled %u ms after the load barrier's world receipt",
                            unsigned(GetTickCount()-m_worldSettleSince));m_worldSettleSince=0;}
                    const NpcReplicaBootstrapKey key{authority,m_bootstrapKey.hostNonce,m_bootstrapKey.clientNonce,
                        m_bootstrapKey.sequence,m_bootstrapKey.generation,authority!=SteamTransport::Get().SelfSteamId()};
                    // The load barrier and current native world must agree
                    // before either bootstrap spends its admission deadline.
                    // Both APIs independently retain this exact first receipt.
                    if((!m_npcOut&&!NpcReplicaBootstrapWorldReady(key))||(key.client&&!NativePlayerHealthBootstrapWorldReady(
                        key.host,key.hostNonce,key.clientNonce,key.sequence,key.generation))){
                        FailGameplayAdmission("load_ready_native_bootstrap_receipt_refused");
                    }else{
                        m_ingressReady=true;NpcPositionChannelEnable(true);m_nextDoorArm=0;
                        const uint32_t at=GetTickCount();m_bootstrapWorldAt=m_npcOut?(at?at:1):NpcReplicaBootstrapRead().worldReadyAt;
                        if(m_npcOut)NpcPositionChannelEnable(false);
                        m_bootstrapState="constructing_native_baselines";
                    }
                }
            }
            crash_record::Phase("session: the own player replaced");TickPlayerRound();
            if(m_ingressReady&&!m_bootstrapFailed){
                crash_record::Phase("session: players");cost.To(frame_cost::Part::Players);if(m_round.LinkOpen())PlayerChannelTick(m_avatarPeers.data(),peers,true,authority,m_gameplayReady);
                crash_record::Phase("session: NPCs");cost.To(frame_cost::Part::Npcs);// For the moment without an own player the engine's roster cannot be read (npc_position_native.cpp): nothing of it has changed.
                if(!m_relink||PlayerSwapPlayerThere())NpcPositionChannelTick(authority,m_avatarPeers.data(),peers);
                crash_record::Phase("session: Alien, hiding");cost.To(frame_cost::Part::Npcs);AlienChannelTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
                cost.To(frame_cost::Part::World);
                // The host tells the start of a drag-out before "he is out" of the same frame: the friend's machine can begin it only from inside.
                if(FeatureRecoveryRunning(feature_recovery::Feature::HidingKill))HidingKillChannelCollectSource();
                if(FeatureRecoveryRunning(feature_recovery::Feature::Hiding))HidingChannelTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
                if(FeatureRecoveryRunning(feature_recovery::Feature::HidingKill))HidingKillChannelTick(authority,m_avatarPeers.data(),peers);
            }
            crash_record::Phase("session: admission");cost.To(frame_cost::Part::Other);TickGameplayAdmission(authority);
            crash_record::Phase("session: pickups, tools, access");cost.To(frame_cost::Part::World);
            if(FeatureRecoveryRunning(feature_recovery::Feature::Pickups))PickupChannelTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
            if(FeatureRecoveryRunning(feature_recovery::Feature::Tools))ToolChannelTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
            AccessChannelTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
            crash_record::Phase("session: native events");NativeEventChannelTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
            crash_record::Phase("session: story, lifts, scenes, beats, films");const bool world=WorldReady();
            StoryTriggersTick(authority,m_avatarPeers.data(),peers,world);
            LiftRidesTick(authority,m_avatarPeers.data(),peers,world);
            SceneRelayTick(authority,m_avatarPeers.data(),peers,world);
            // With one load the friend's own dice are held from its load on, and a level's arrival may hang behind one: AmbientScriptMemory's
            // deactivate_encounters lets the player go and fades the picture in. Its player then never moved, its first sample never came, and the
            // admission waited 60 s for it (one_load_after_image). So the beats begin as soon as the two are connected.
            {const auto load=LoadChannelRead();const bool early=m_ingressReady&&load.gameplayReady&&load.transitionCycle&&!std::strcmp(load.transitionMode,"state");
             BeatRelayTick(authority,m_avatarPeers.data(),peers,world||early);}
            MovieRelayTick(authority,m_avatarPeers.data(),peers,world,LoadChannelPeerSuspended()||LoadChannelRead().transitioning);
            crash_record::Phase("session: rewire, spectate, objectives, activity");RewireRelayTick(authority,m_avatarPeers.data(),peers,world);
            ContainerDoorsTick(authority,m_avatarPeers.data(),peers,world);
            EndingTick(authority,m_avatarPeers.data(),peers,world);
            OwnDeathTick(authority,m_avatarPeers.data(),peers,m_gameplayReady&&world);
            DeviceScreensTick(authority,m_avatarPeers.data(),peers,m_gameplayReady&&world);
            VentAmbushTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
            DeviceInUseTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
            GiveItemTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
            SharedRecordingsTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
            SpectateTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
            ObjectiveMirrorTick(authority,m_avatarPeers.data(),peers,world);
            WorldActivityTick(authority,world);NpcAttackPacingTick(authority,m_gameplayReady);
            crash_record::Phase("session: doors, senses, voices");cost.To(frame_cost::Part::Doors);
            if(world){
                if(!DoorChannelRead().enabled&&now>=m_nextDoorArm){m_nextDoorArm=now+1;DoorChannelEnable(true);}
                DoorChannelTick(authority,m_avatarPeers.data(),peers);}
            cost.To(frame_cost::Part::Npcs);
            if(m_gameplayReady){
                NpcHearingTick(authority,m_avatarPeers.data(),peers);
                OwnActsTick(authority,m_avatarPeers.data(),peers);
                DirectorExposureTick(authority,m_avatarPeers.data(),peers);
                NpcVoiceTick(authority,m_avatarPeers.data(),peers);
                NpcTensionTick(authority,m_avatarPeers.data(),peers);
                NpcNativeActionTick(authority,m_avatarPeers.data(),peers);
            }
            PingTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
            PlayerKeysTick(authority,m_avatarPeers.data(),peers,m_gameplayReady);
        }
    }else{
        AvatarChannelTick(m_avatarPeers.data(),peers);
        DoorChannelTick(authority,m_avatarPeers.data(),peers);
        NpcPositionChannelTick(authority,m_avatarPeers.data(),peers);
    }
    cost.To(frame_cost::Part::Other);
    if(cfg.multiplayerAlpha){TickHostKeep();TickPeerSuspension();}

    // Forget peers that have gone quiet -- a crashed game never sends Bye.
    GameState::Get().ExpireRemotes(now, 5.0);

    cost.To(frame_cost::Part::Network);
    for (const ReceivedPacket& pkt : SteamTransport::Get().Poll())
        HandlePacket(pkt.sender, pkt.data.data(), static_cast<uint32_t>(pkt.data.size()));
    cost.To(frame_cost::Part::Other);

    // A host does not know a joiner exists until their first packet arrives,
    // at which point the transport authorises them. Greet anyone new so both
    // ends learn each other's name rather than showing a generic 'player'.
    const size_t peerCount = SteamTransport::Get().Peers().size();
    if (peerCount > m_lastPeerCount)
    {
        MsgHello hello = {};
        FillHeader(hello.header, MsgType::Hello);
        strncpy(hello.name, cfg.playerName.c_str(), sizeof(hello.name) - 1);
        SteamTransport::Get().Broadcast(&hello, sizeof(hello), P2PSend::Reliable);
        AIMP_INFO("peer count %zu -> %zu, greeting", m_lastPeerCount, peerCount);
    }
    m_lastPeerCount = peerCount;

    // A connection that is silent looks identical to one that is broken, so
    // when we have peers but have never heard anything back, ask Steam what it
    // actually thinks of the link and put that in the log.
    if (peerCount > 0 && m_recv == 0 && now >= m_nextDiag)
    {
        m_nextDiag = now + 5.0;
        AIMP_WARN("connected to %zu peer(s), sent %llu packets, received NOTHING. "
                  "%s session state:", peerCount,
                  static_cast<unsigned long long>(m_sent), udp ? "UDP link" : "Steam");
        SteamTransport::Get().LogSessionStates();
    }

    if(cfg.multiplayerAlpha){TickHostKeep();TickPeerSuspension();}
    const double interval = 1.0 / (cfg.sendRateHz > 0 ? cfg.sendRateHz : 20);
    if ((!cfg.multiplayerAlpha||m_gameplayReady)&&now >= m_nextSend && GameState::Get().CameraValid())
    {
        m_nextSend = now + interval;
        SendPose();
    }
}

} // namespace aimp
