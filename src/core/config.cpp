#include "core/config.h"
#include "game/friend_acts.h"
#include "core/body_parts.h"
#include "core/device_steps.h"
#include "core/log.h"
#include "core/relaunch.h"
#include "core/relaunch_model.h"
#include "net/role_policy.h"
#include "game/full_player_appearance.h"
#include "game/checkpoint_slot.h"

#include <windows.h>
#include <algorithm>
#include <cstdlib>

namespace aimp {
namespace {

std::string ReadStr(const char* section, const char* key, const char* def, const std::string& file)
{
    char buf[512] = {};
    GetPrivateProfileStringA(section, key, def, buf, sizeof(buf), file.c_str());
    return std::string(buf);
}

bool ReadBool(const char* section, const char* key, bool def, const std::string& file)
{
    const std::string v = ReadStr(section, key, def ? "1" : "0", file);
    return v == "1" || v == "true" || v == "yes" || v == "on";
}

int ReadInt(const char* section, const char* key, int def, const std::string& file)
{
    return static_cast<int>(GetPrivateProfileIntA(section, key, def, file.c_str()));
}

// A twin testbed launch (tools/twin_harness.py sets AIMP_TWIN=<instance>),
// also when the twin runtime then refused (unsupported AI.exe): the harness
// still needs status.json to report that refusal (twin_inactive).
bool TwinLaunch()
{
    char value[8] = {};
    return GetEnvironmentVariableA("AIMP_TWIN", value, sizeof(value)) > 0;
}

} // namespace

Config& Config::Get()
{
    static Config s;
    return s;
}

void Config::Load()
{
    path = ModuleDir() + "\\aimp.ini";
    // A twin testbed launch always keeps the agent mailbox.
    agentFiles = TwinLaunch();
    g_diagnosticFloorMs.store(agentFiles ? 0u : 30000u, std::memory_order_relaxed);

    if (GetFileAttributesA(path.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        AIMP_WARN("no aimp.ini at %s -- using defaults", path.c_str());
        return;
    }

    enabled    = ReadBool("general", "enabled", enabled, path);
    console    = ReadBool("general", "console", console, path);
    playerName = ReadStr("general", "name", playerName.c_str(), path);

    mode       = ReadStr("net", "mode", mode.c_str(), path);
    sendRateHz = ReadInt("net", "send_rate_hz", sendRateHz, path);
    multiplayerAlpha = ReadBool("net", "multiplayer_alpha", multiplayerAlpha, path);
    autoRelaunch    = ReadBool("net", "auto_relaunch", autoRelaunch, path);
    readProfileFirst = ReadBool("net", "read_profile_first", readProfileFirst, path);
    friendComesBack = ReadBool("net", "friend_comes_back", friendComesBack, path);
    versionNotice   = ReadBool("net", "version_notice", versionNotice, path);
    sessionSaves    = ReadBool("net", "session_saves", sessionSaves, path);
    copyFallRepair  = ReadBool("spawn", "copy_fall_repair", copyFallRepair, path);
    copyCarry       = ReadBool("spawn", "copy_carry", copyCarry, path);
    copyRides       = ReadBool("spawn", "copy_rides", copyRides, path);
    relaunchDelayS  = (std::min)((std::max)(ReadInt("net", "relaunch_delay_s", relaunchDelayS, path), 2), 60);
    relaunchCap     = (std::min)((std::max)(ReadInt("net", "relaunch_cap", relaunchCap, path), 1), 10);
    relaunchWindowS = (std::min)((std::max)(ReadInt("net", "relaunch_window_s", relaunchWindowS, path), 60), 7200);
    npcPassiveReplicas = ReadBool("net", "npc_passive_replicas", npcPassiveReplicas, path);
    npcUnseenHarmless  = ReadBool("net", "npc_unseen_harmless", npcUnseenHarmless, path);
    fairGrab           = ReadBool("net", "fair_grab", fairGrab, path);
    grabCountsWhenShown = ReadBool("net", "grab_counts_when_shown", grabCountsWhenShown, path);
    friendInVent       = ReadBool("net", "friend_in_vent", friendInVent, path);
    grabGlide          = ReadBool("spawn", "grab_glide", grabGlide, path);
    npcHostRuns        = ReadBool("net", "npc_host_runs", npcHostRuns, path);
    heldPlayerSent     = ReadBool("net", "held_player_sent", heldPlayerSent, path);
    npcHeldAgain       = ReadBool("net", "npc_held_again", npcHeldAgain, path);
    npcCutsceneActors  = ReadBool("net", "npc_cutscene_actors", npcCutsceneActors, path);
    alienLegacyChannel = ReadBool("net", "alien_legacy_channel", alienLegacyChannel, path);
    npcPoseRate        = ReadBool("net", "npc_pose_rate", npcPoseRate, path);
    triggerPolicy      = ReadBool("net", "trigger_policy", triggerPolicy, path);
    liftRelay          = ReadBool("net", "lift_relay", liftRelay, path);
    liftZoneReport     = ReadBool("net", "lift_zone_report", liftZoneReport, path);
    sceneRelay         = ReadBool("net", "scene_relay", sceneRelay, path);
    sceneGather        = ReadBool("net", "scene_gather", sceneGather, path);
 sceneTogether      = ReadStr("net", "scene_together", sceneTogether.c_str(), path);
 talkEither         = ReadBool("net", "talk_either", talkEither, path);
    exitWaitsForScene  = ReadBool("net", "exit_waits_for_scene", exitWaitsForScene, path);
    beatRelay          = ReadBool("net", "beat_relay", beatRelay, path);
    beatOwnPlayer      = ReadBool("net", "beat_own_player", beatOwnPlayer, path);
    exitPress          = ReadBool("net", "exit_press", exitPress, path);
    sharedMoments      = ReadBool("net", "shared_moments", sharedMoments, path);
    wayWaits           = ReadBool("net", "way_waits", wayWaits, path);
    clockGameOver      = ReadBool("net", "clock_game_over", clockGameOver, path);
    endingTogether     = ReadBool("net", "ending_together", endingTogether, path);
    ownDeaths          = ReadBool("net", "own_deaths", ownDeaths, path);
    friendActs         = friend_acts::Parse(ReadStr("net", "friend_acts", "levers, torch", path).c_str()) | (sharedMoments ? friend_acts::Explosion | friend_acts::Moments : 0u) | (clockGameOver ? friend_acts::Solace : 0u);
    movieRelay         = ReadBool("net", "movie_relay", movieRelay, path);
    objectiveMirror    = ReadBool("net", "objective_mirror", objectiveMirror, path);
    pauseSync          = ReadBool("net", "pause_sync", pauseSync, path);
    mapKeepsRunning    = ReadBool("net", "map_keeps_running", mapKeepsRunning, path);
    doorPredict        = ReadBool("net", "door_predict", doorPredict, path);
    evenSendRate       = ReadBool("net", "even_send_rate", evenSendRate, path);
    adaptiveDelay      = ReadBool("net", "adaptive_delay", adaptiveDelay, path);
    npcNewsAtOnce      = ReadBool("net", "npc_news_at_once", npcNewsAtOnce, path);
    npcDeathFall       = ReadBool("net", "npc_death_fall", npcDeathFall, path);
    npcKillPicture     = ReadBool("net", "npc_kill_picture", npcKillPicture, path);
    npcPoseHoldMs      = (std::min)((std::max)(ReadInt("net", "npc_pose_hold_ms", npcPoseHoldMs, path), 0), 1000);
    alienWalkOn        = ReadBool("net", "alien_walk_on", alienWalkOn, path);
    npcRunSpeed        = static_cast<float>((std::min)((std::max)(ReadInt("net", "npc_run_speed", static_cast<int>(npcRunSpeed), path), 3), 12));
    pickupAtOnce       = ReadBool("net", "pickup_at_once", pickupAtOnce, path);
    edgeCatchUpMs      = ReadInt("net", "edge_catch_up_ms", edgeCatchUpMs, path);
    toolRefusalRecover = ReadBool("net", "tool_refusal_recover", toolRefusalRecover, path);
    rewireRelay        = ReadBool("net", "rewire_relay", rewireRelay, path);
    containerDoors     = ReadBool("net", "container_doors", containerDoors, path);
    ventAmbush         = ReadBool("net", "vent_ambush", ventAmbush, path);
    deviceInUse        = ReadBool("net", "device_in_use", deviceInUse, path);
    shareRecordings    = ReadBool("net", "share_recordings", shareRecordings, path);
    giveItems          = ReadBool("net", "give_items", giveItems, path);
    givePad            = ReadBool("net", "give_pad", givePad, path);
    if (const std::string key = ReadStr("net", "give_key", "", path); key.size() == 1 && ((key[0] >= 'a' && key[0] <= 'z') || (key[0] >= 'A' && key[0] <= 'Z') || (key[0] >= '0' && key[0] <= '9')))
        giveKey = key[0] >= 'a' ? key[0] - 'a' + 'A' : key[0];
    levelParity        = ReadBool("net", "level_parity", levelParity, path);
    flashback          = ReadBool("net", "flashback", flashback, path);
    checkpointSlot  = ReadStr("net", "checkpoint_slot", checkpointSlot.c_str(), path);
    // [net] checkpoint (2026-12) names the same choice and wins when present:
    // auto | 0 | 1 | CHSV00 | CHSV01 | MSSVnn (game/checkpoint_slot.h).
    const std::string checkpointChoice = ReadStr("net", "checkpoint", "", path);
    if (!checkpointChoice.empty()) checkpointSlot = checkpointChoice;
    {
        checkpoint_slot::Policy policy = checkpoint_slot::Policy::Auto;
        unsigned mission = 0;
        if (!checkpoint_slot::Parse(checkpointSlot, policy, mission))
        {
            AIMP_WARN("config: unknown [net] checkpoint '%s' (auto, 0, 1, CHSV00, CHSV01 or MSSVnn); using auto",
                      checkpointSlot.c_str());
            checkpointSlot = "auto";
        }
    }
    joinImage       = ReadStr("net", "join_image", joinImage.c_str(), path);
    deathRejoin     = ReadBool("net", "death_rejoin", deathRejoin, path);
    rejoinInventory = ReadBool("net", "rejoin_inventory", rejoinInventory, path);
    friendItemsWithSave = ReadBool("net", "friend_items_with_save", friendItemsWithSave, path);
    arrivalSpread   = ReadBool("net", "arrival_spread", arrivalSpread, path);
    spectate        = ReadBool("net", "spectate", spectate, path);
    spectateStation = ReadBool("net", "spectate_station", spectateStation, path);
    standUpInside = ReadBool("net", "stand_up_inside", standUpInside, path);
    spectateFreeLook = ReadBool("net", "spectate_free_look", spectateFreeLook, path);
    reviveMedkit = ReadBool("net", "revive_medkit", reviveMedkit, path);
    spectateLevelView = ReadBool("net", "spectate_level_view", spectateLevelView, path);
    spectateDevices = ReadBool("net", "spectate_devices", spectateDevices, path);
    arrivalProtected = ReadBool("net", "arrival_protected", arrivalProtected, path);
    afterKill       = ReadBool("net", "after_kill", afterKill, path);
    stationPauseS   = (std::min)((std::max)(ReadInt("net", "station_pause_s", stationPauseS, path), 0), 90);
    restoreWait     = ReadBool("net", "restore_wait", restoreWait, path);
    spectateReturnS = ReadInt("net", "spectate_return_s", spectateReturnS, path);
    shareSaves      = ReadBool("share", "saves", shareSaves, path);
    shareLogs       = ReadBool("share", "logs", shareLogs, path);
    if (joinImage != "auto" && joinImage != "file")
    {
        AIMP_WARN("config: unknown [net] join_image '%s'; using auto", joinImage.c_str());
        joinImage = "auto";
    }
    levelExit       = ReadStr("net", "level_exit", levelExit.c_str(), path);
    if (levelExit != "end_session" && levelExit != "hold" && levelExit != "allow")
    {
        AIMP_WARN("config: unknown [net] level_exit '%s'; using end_session", levelExit.c_str());
        levelExit = "end_session";
    }
    levelTransition = ReadStr("net", "level_transition", levelTransition.c_str(), path);
    copySteer = ReadBool("net", "copy_steer", copySteer, path);
    copyHolds = ReadBool("net", "copy_holds", copyHolds, path);
    copyFollowsBusy = ReadBool("net", "copy_follows_busy", copyFollowsBusy, path);
    copyFollowsScene = ReadBool("net", "copy_follows_scene", copyFollowsScene, path);
    copyDrive = ReadStr("net", "copy_drive", copyDrive.c_str(), path);
    if (copyDrive != "input" && copyDrive != "position")
    {
        AIMP_WARN("config: unknown [net] copy_drive '%s'; using position", copyDrive.c_str());
        copyDrive = "position";
    }
    copyDriveDelayMs = ReadInt("net", "copy_drive_delay_ms", copyDriveDelayMs, path);
    copyDriveAheadMs = ReadInt("net", "copy_drive_ahead_ms", copyDriveAheadMs, path);
    levelTogether = ReadBool("net", "level_together", levelTogether, path);
    shortLoadingScreen = ReadBool("net", "short_loading_screen", shortLoadingScreen, path);
    arrivalCover = ReadBool("net", "arrival_cover", arrivalCover, path);
    arrivalShownEarly = ReadBool("net", "arrival_shown_early", arrivalShownEarly, path);
    levelWarm = ReadBool("net", "level_warm", levelWarm, path);
    imageDatagrams = ReadBool("net", "image_datagrams", imageDatagrams, path);
    arrivalInImage = ReadBool("net", "arrival_in_image", arrivalInImage, path);
    pictureCheck = ReadBool("net", "picture_check", pictureCheck, path);
    oneLoadLevels = ReadStr("net", "one_load_levels", oneLoadLevels.c_str(), path);
    levelState = ReadStr("net", "level_state", levelState.c_str(), path);
    if (levelState != "auto" && levelState != "off" && levelState != "shadow")
    {
        AIMP_WARN("config: unknown [net] level_state '%s'; using off", levelState.c_str());
        levelState = "off";
    }
    playerSwap = ReadBool("net", "player_swap", playerSwap, path);
    playerSwapMode = ReadStr("net", "player_swap_mode", playerSwapMode.c_str(), path);
    if (playerSwapMode != "local" && playerSwapMode != "image")
    {
        AIMP_WARN("config: unknown [net] player_swap_mode '%s'; using local", playerSwapMode.c_str());
        playerSwapMode = "local";
    }
    hostDeathRejoin = ReadBool("net", "host_death_rejoin", hostDeathRejoin, path);
    waitForFriend = ReadInt("net", "wait_for_friend", waitForFriend, path);
    waitForFriendS = ReadInt("net", "wait_for_friend_s", waitForFriendS, path);
    leftPartnerS = ReadInt("net", "left_partner_s", leftPartnerS, path);
    if (leftPartnerS < 15 || leftPartnerS > 60) leftPartnerS = leftPartnerS < 15 ? 15 : 60;
    if (levelTransition != "end" && levelTransition != "carry" && levelTransition != "image" && levelTransition != "state")
    {
        AIMP_WARN("config: unknown [net] level_transition '%s'; using end", levelTransition.c_str());
        levelTransition = "end";
    }
    copyRelocation  = ReadBool("net", "copy_relocation", copyRelocation, path);

    const std::string peer = ReadStr("net", "peer_steamid", "0", path);
    peerSteamId = _strtoui64(peer.c_str(), nullptr, 10);

    transport  = ReadStr("net", "transport", transport.c_str(), path);
    udpBind    = ReadStr("net", "udp_bind", udpBind.c_str(), path);
    udpPort    = ReadInt("net", "udp_port", udpPort, path);
    udpPeer    = ReadStr("net", "udp_peer", udpPeer.c_str(), path);

    twinInstance    = ReadStr("twin", "instance", twinInstance.c_str(), path);
    twinHeadless    = ReadBool("twin", "headless", twinHeadless, path);
    twinWidth       = ReadInt("twin", "width", twinWidth, path);
    twinHeight      = ReadInt("twin", "height", twinHeight, path);
    twinBlockSaves  = ReadBool("twin", "block_saves", twinBlockSaves, path);
    twinFrameCapFps = ReadInt("twin", "frame_cap", twinFrameCapFps, path);

    lobbyEnabled    = ReadBool("lobby", "enabled", lobbyEnabled, path);
    lobbyType       = ReadStr("lobby", "type", lobbyType.c_str(), path);
    lobbyMaxMembers = ReadInt("lobby", "max_members", lobbyMaxMembers, path);
    const std::string invite = ReadStr("lobby", "invite_steamid", "0", path);
    inviteSteamId = _strtoui64(invite.c_str(), nullptr, 10);

    skipIntro             = ReadBool("game", "skip_intro", skipIntro, path);
    spawnGuard            = ReadBool("game", "spawn_guard", spawnGuard, path);

    drawMarkers           = ReadBool("render", "draw_markers", drawMarkers, path);
    drawCalibrationMarker = ReadBool("render", "draw_calibration_marker", drawCalibrationMarker, path);
    transposeViewProj     = ReadBool("render", "transpose_viewproj", transposeViewProj, path);
    partnerMarker         = ReadBool("render", "partner_marker", partnerMarker, path);
    hudNotices            = ReadBool("render", "hud_notices", hudNotices, path);
    partnerMarkerMinM     = static_cast<float>(ReadInt("render", "partner_marker_min_m", static_cast<int>(partnerMarkerMinM), path));
    if (!(partnerMarkerMinM >= 0.0f)) partnerMarkerMinM = 0.0f;
    if (partnerMarkerMinM > 500.0f) partnerMarkerMinM = 500.0f;
    {
        int pct = ReadInt("render", "partner_marker_alpha_pct", static_cast<int>(partnerMarkerAlpha * 100.0f + 0.5f), path);
        if (pct < 5) pct = 5;
        if (pct > 100) pct = 100;
        partnerMarkerAlpha = static_cast<float>(pct) / 100.0f;
    }

    playerModel   = ReadStr("render", "player_model", playerModel.c_str(), path);
    sceneRender   = ReadBool("render", "scene_render", sceneRender, path);
    sceneInjectIndex = ReadInt("render", "scene_inject_index", sceneInjectIndex, path);
    occlude       = ReadBool("render", "occlude", occlude, path);
    depthFunc     = ReadStr("render", "depth_func", depthFunc.c_str(), path);
    debugFakePeer = ReadBool("debug", "fake_peer", debugFakePeer, path);
    debugDummy    = ReadBool("debug", "dummy", debugDummy, path);
    debugFakeCheckpointMismatch = ReadInt("debug", "fake_checkpoint_mismatch", debugFakeCheckpointMismatch, path);
    debugFakeVersion = ReadBool("debug", "fake_version", debugFakeVersion, path);
    if (debugFakeCheckpointMismatch < 0 || debugFakeCheckpointMismatch > 2) debugFakeCheckpointMismatch = 0;
    debugAdmissionReadyDelayMs = ReadInt("debug", "admission_ready_delay_ms", 0, path);
    playerRefuseEvery = ReadInt("debug", "player_refuse_every", playerRefuseEvery, path);
    debugNpcRefuseFirst = unsigned(std::strtoul(ReadStr("debug", "npc_refuse_first", "0", path).c_str(), nullptr, 16));
    debugNpcNeverBind = unsigned(std::strtoul(ReadStr("debug", "npc_never_bind", "0", path).c_str(), nullptr, 16));
    pairedEndDrops = ReadInt("debug", "paired_end_drops", pairedEndDrops, path);
    debugStepBankFailed = ReadBool("debug", "step_bank_failed", debugStepBankFailed, path);
    debugHeldTrace = ReadBool("debug", "held_trace", debugHeldTrace, path);
    debugAlienStepTrace = ReadBool("debug", "alien_step_trace", debugAlienStepTrace, path);
    debugCopyAnimationHang = ReadBool("debug", "copy_animation_hang", debugCopyAnimationHang, path);
    debugSceneBodyRule = ReadBool("debug", "scene_body_rule", debugSceneBodyRule, path);
    debugCopyIdentity = ReadBool("debug", "copy_identity", debugCopyIdentity, path);
    debugEngineGuards = ReadBool("debug", "engine_guards", debugEngineGuards, path);
    debugUiThreadStartMs = ReadInt("debug", "ui_thread_start_ms", debugUiThreadStartMs, path);
    debugUiThreadHoldMs = ReadInt("debug", "ui_thread_hold_ms", debugUiThreadHoldMs, path);
    playerKeys = ReadBool("debug", "player_keys", playerKeys, path);
    debugHotkeys = ReadBool("debug", "hotkeys", debugHotkeys, path);
    playerNoResend = ReadBool("debug", "player_no_resend", playerNoResend, path);
    debugAlienRemotePerception = ReadBool("debug", "alien_remote_perception", true, path);
    debugAlienIgnoreRemotePlayer = ReadBool("debug", "alien_ignore_remote_player", false, path);
    debugNpcIgnoreRemotePlayer = ReadBool("debug", "npc_ignore_remote_player", false, path);
    debugNpcIgnoreLocalPlayer = ReadBool("debug", "npc_ignore_local_player", false, path);
    debugAlienIgnoreLocalPlayer = ReadBool("debug", "alien_ignore_local_player", false, path);
    {const int v = ReadInt("debug", "alien_hint_ms", 0, path); debugAlienHintMs = v > 0 ? unsigned(v) : 0;}
    debugSecondAlienGuard = ReadBool("debug", "second_alien_guard", true, path);
    debugAlienLockerSearchLearned = ReadBool("debug", "alien_locker_search_learned", false, path);
    if (debugAdmissionReadyDelayMs < 0 || debugAdmissionReadyDelayMs > 600000) debugAdmissionReadyDelayMs = 0;
    debugAdmissionReadyDelayStage = ReadStr("debug", "admission_ready_delay_stage", "native", path);
    debugHidingBaselineRefusals = ReadInt("debug", "hiding_baseline_refusals", 0, path);
    if (debugHidingBaselineRefusals < 0 || debugHidingBaselineRefusals > 8) debugHidingBaselineRefusals = 0;
    debugDoorRequestRefusals = ReadInt("debug", "door_request_refusals", 0, path);
    if (debugDoorRequestRefusals < 0 || debugDoorRequestRefusals > 8) debugDoorRequestRefusals = 0;
    debugToolRefusals = ReadInt("debug", "tool_refusals", 0, path);
    if (debugToolRefusals < 0 || debugToolRefusals > 8) debugToolRefusals = 0;
    debugLobbyDropMs = ReadInt("debug", "lobby_drop_ms", 0, path);
    debugHidingTold = ReadInt("debug", "hiding_told", 0, path);
    if (debugLobbyDropMs < 0 || debugLobbyDropMs > 600000) debugLobbyDropMs = 0;
    linkStatsS = ReadInt("net", "link_stats_s", linkStatsS, path);
    if (linkStatsS < 0) linkStatsS = 0;
    if (linkStatsS > 0 && linkStatsS < 5) linkStatsS = 5;
    if (linkStatsS > 600) linkStatsS = 600;
    debugLootSeedOffset = ReadInt("debug", "loot_seed_offset", 0, path);
    debugMovieMissing = ReadStr("debug", "movie_missing", "", path);
    debugNpcDynamicDialogue = ReadBool("debug", "npc_dynamic_dialogue", false, path);
    scanBoneBuffers = ReadBool("debug", "scan_bone_buffers", scanBoneBuffers, path);
    debugAgent = ReadBool("debug", "agent", debugAgent, path);
    agentFiles = debugAgent || TwinLaunch();
    debugNpcDrawChecks = ReadInt("debug", "npc_draw_checks", agentFiles ? 1 : 0, path);
    g_diagnosticFloorMs.store(agentFiles ? 0u : 30000u, std::memory_order_relaxed);
    hdrEncode = ReadInt("render", "hdr_encode", 1, path) != 0;
    pokeFields = ReadStr("debug", "poke_fields", "", path);
    showCharacters = ReadBool("debug", "show_characters", showCharacters, path);
    playerAlpha = static_cast<float>(ReadInt("render", "player_alpha_pct", 100, path)) / 100.0f;
    gbufferRender        = ReadBool("render", "gbuffer_render", gbufferRender, path);
    gbufSpecular         = ReadInt("render", "gbuf_specular_pct",  66, path) / 100.0f;
    gbufRoughness        = ReadInt("render", "gbuf_roughness_pct", 44, path) / 100.0f;
    gbufMatAlpha         = ReadInt("render", "gbuf_mat_alpha_pct", 22, path) / 100.0f;
    gbufEmissiveAlpha    = ReadInt("render", "gbuf_emissive_alpha_pct", 50, path) / 100.0f;
    gbufViewSpaceNormals = ReadBool("render", "gbuf_view_space_normals", gbufViewSpaceNormals, path);
    dummyDistance = static_cast<float>(ReadInt("debug", "dummy_distance_cm", 250, path)) / 100.0f;
    dummySideOffset = static_cast<float>(ReadInt("debug", "dummy_side_offset_cm", 400, path)) / 100.0f;
    interpDelay   = static_cast<float>(ReadInt("debug", "interp_delay_ms", 100, path)) / 1000.0f;
    spawnIdentity = ReadStr("spawn", "identity", spawnIdentity.c_str(), path);
    spawnDistance = static_cast<float>(ReadInt("spawn", "distance_cm", 250, path)) / 100.0f;
    spawnTemplate = ReadStr("spawn", "template", spawnTemplate.c_str(), path);
    spawnHandle   = ReadStr("spawn", "handle", spawnHandle.c_str(), path);
    remoteAppearance = ReadStr("spawn", "remote_appearance", remoteAppearance.c_str(), path);
    remoteSound = ReadStr("spawn", "remote_sound", remoteSound.c_str(), path);
    levelPackages = ReadStr("spawn", "level_packages", levelPackages.c_str(), path);
    remoteTorch = ReadBool("spawn", "remote_torch", remoteTorch, path);
    remoteSuit = ReadBool("spawn", "remote_suit", remoteSuit, path);
    remoteProtection = ReadBool("spawn", "remote_protection", remoteProtection, path);
    remoteTraversal = ReadBool("spawn", "remote_traversal", remoteTraversal, path);
    remoteAnimationTime = ReadBool("spawn", "remote_animation_time", remoteAnimationTime, path);
    remoteProps = ReadBool("spawn", "remote_props", remoteProps, path);
    remoteHand = ReadBool("spawn", "remote_hand", remoteHand, path);
    remoteStages = ReadBool("spawn", "remote_stages", remoteStages, path);
    remoteDeviceScreens = ReadBool("spawn", "remote_device_screens", remoteDeviceScreens, path);
    remoteKeypadScreen = ReadBool("spawn", "remote_keypad_screen", remoteKeypadScreen, path);
    remoteRewireMap = ReadBool("spawn", "remote_rewire_map", remoteRewireMap, path);
    remoteSmooth = ReadBool("spawn", "remote_smooth", remoteSmooth, path);
    remoteLife = ReadInt("spawn", "remote_life", remoteLife, path); if (remoteLife < 0 || remoteLife > 63) remoteLife = 0;
    remoteDeviceBody = body_parts::Of(ReadStr("spawn", "remote_device_body", "terminals, vents, ventout", path));
    remoteGait = ReadBool("spawn", "remote_gait", remoteGait, path);
    remoteDeviceSteps = device_steps::Of(ReadStr("spawn", "remote_device_steps", "levers, highlevers, cranks, fuses", path));
    remoteDeviceFeet = ReadBool("spawn", "remote_device_feet", remoteDeviceFeet, path);
    remoteDuck = ReadBool("spawn", "remote_duck", remoteDuck, path);
    remoteCrouchShape = ReadBool("spawn", "remote_crouch_shape", remoteCrouchShape, path);
    remoteSteps = ReadBool("spawn", "remote_steps", remoteSteps, path);
    remoteLockers = ReadBool("spawn", "remote_lockers", remoteLockers, path);
    lockerSound = ReadStr("spawn", "locker_sound", lockerSound.c_str(), path);
    lockerSoundM = static_cast<float>(ReadInt("spawn", "locker_sound_m", static_cast<int>(lockerSoundM), path));
    if (!(lockerSoundM >= 0.f && lockerSoundM <= 50.f)) lockerSoundM = 5.f;
    if (lockerSound != "authored" && lockerSound != "strongbox" && lockerSound != "latch") {
        AIMP_WARN("config: unknown [spawn] locker_sound '%s'; using authored", lockerSound.c_str());
        lockerSound = "authored";
    }
    ping = ReadBool("net", "ping", ping, path);
    pingKey = ReadStr("net", "ping_key", pingKey.c_str(), path);
    pingPad = ReadStr("net", "ping_pad", pingPad.c_str(), path);
    pingSound = ReadBool("net", "ping_sound", pingSound, path);
    trackerPartner = ReadStr("spawn", "tracker_partner", trackerPartner.c_str(), path);
    trackerPartnerLook = ReadStr("spawn", "tracker_partner_look", trackerPartnerLook.c_str(), path);
    trackerPartnerColor = ReadStr("spawn", "tracker_partner_color", trackerPartnerColor.c_str(), path);
    remoteArmPin = ReadBool("spawn", "remote_arm_pin", remoteArmPin, path);
    remoteClean = ReadBool("spawn", "remote_clean", remoteClean, path);
    remoteItemFollow = ReadBool("spawn", "remote_item_follow", remoteItemFollow, path);
    remoteAimFollow = ReadBool("spawn", "remote_aim_follow", remoteAimFollow, path);
    remoteItemLook = ReadBool("spawn", "remote_item_look", remoteItemLook, path);
    remoteStoryItems = ReadBool("spawn", "remote_story_items", remoteStoryItems, path);
    steadyRagdolls   = ReadBool("spawn", "steady_ragdolls", steadyRagdolls, path);
    if (remoteSound != "positional" && remoteSound != "native") {
        AIMP_WARN("config: unknown [spawn] remote_sound '%s'; using positional", remoteSound.c_str());
        remoteSound = "positional";
    }
    secondAlien = ReadBool("spawn", "second_alien", secondAlien, path);
    alienEverywhere = ReadBool("spawn", "alien_everywhere", alienEverywhere, path);
    coopDifficulty = ReadInt("spawn", "coop_difficulty", coopDifficulty, path);
    if (coopDifficulty < 0) coopDifficulty = 0;
    if (coopDifficulty > 3) coopDifficulty = 3;
    spawnAlien = ReadBool("spawn", "alien", spawnAlien, path);
    spawnAlienDelayS = ReadInt("spawn", "alien_delay_s", spawnAlienDelayS, path);
    spawnAlienEntry = ReadStr("spawn", "alien_entry", spawnAlienEntry.c_str(), path);
    if (spawnAlienEntry != "origin" && spawnAlienEntry != "reception") spawnAlienEntry = "reception";
    spawnAlienClearM = static_cast<float>(ReadInt("spawn", "alien_clear_m", static_cast<int>(spawnAlienClearM), path));
    if (!(spawnAlienClearM >= 0.0f)) spawnAlienClearM = 0.0f;
    if (spawnAlienClearM > 50.0f) spawnAlienClearM = 50.0f;
    if (spawnAlienDelayS < 0) spawnAlienDelayS = 0;
    if (spawnAlienDelayS > 600) spawnAlienDelayS = 600;
    {
        FullPlayerAppearance parsed{};
        if (!ParseFullPlayerAppearance(remoteAppearance.c_str(), parsed)) {
            AIMP_WARN("config: unknown [spawn] remote_appearance '%s'; using first_person", remoteAppearance.c_str());
            parsed = FullPlayerAppearance::FirstPerson;
        }
        remoteAppearance = FullPlayerAppearanceName(parsed);
    }
    ownershipMode      = ReadStr("ownership", "mode", ownershipMode.c_str(), path);
    if (ownershipMode != "local" && ownershipMode != "window" && ownershipMode != "remote") ownershipMode = "local";
    ownershipOwnDamage = ReadBool("ownership", "own_damage", ownershipOwnDamage, path);
    ownershipYawGate   = ReadBool("ownership", "yaw_gate", ownershipYawGate, path);
    ownershipAlienWindow = ReadBool("ownership", "alien_window", ownershipAlienWindow, path);
    directorFocus      = ReadStr("alien", "director_focus", directorFocus.c_str(), path);
    if (directorFocus != "target" && directorFocus != "host") directorFocus = "target";
    directorTurns      = ReadBool("alien", "director_turns", directorTurns, path);
    directorExposure   = ReadBool("alien", "director_exposure", directorExposure, path);
    directorExposureProbe = ReadBool("alien", "director_exposure_probe", directorExposureProbe, path);
    hidingSearchFlare  = ReadBool("alien", "hiding_search_flare", hidingSearchFlare, path);
    ownershipGunfireWindow = ReadBool("ownership", "gunfire_window", ownershipGunfireWindow, path);
    ownershipCopyShotLookup = ReadBool("ownership", "copy_shot_lookup", ownershipCopyShotLookup, path);
    ownershipCopyBonus = ReadBool("ownership", "copy_bonus", ownershipCopyBonus, path);
    ownershipCopySelfHits = ReadBool("ownership", "copy_self_hits", ownershipCopySelfHits, path);
    hitFeedback        = ReadBool("net", "hit_feedback", hitFeedback, path);
    scriptDamage       = ReadBool("net", "script_damage", scriptDamage, path);
    friendBlastHits    = ReadBool("net", "friend_blast_hits", friendBlastHits, path);
    friendHits         = ReadBool("net", "friend_hits", friendHits, path);
    friendThrows       = ReadBool("net", "friend_throws", friendThrows, path);
    friendShotNoise    = ReadBool("net", "friend_shot_noise", friendShotNoise, path);
    friendHiddenBit    = ReadBool("net", "friend_hidden_bit", friendHiddenBit, path);
    friendBlows        = ReadBool("net", "friend_blows", friendBlows, path);
    ownershipNpcSenseCopy = ReadBool("ownership", "npc_sense_copy", ownershipNpcSenseCopy, path);
    ownershipNpcSightOwner = ReadBool("ownership", "npc_sight_owner", ownershipNpcSightOwner, path);
    ownershipNpcConeCopy = ReadBool("ownership", "npc_cone_copy", ownershipNpcConeCopy, path);
    ownershipNpcNoticeCopy = ReadBool("ownership", "npc_notice_copy", ownershipNpcNoticeCopy, path);
    ownershipStoryGateCopy = ReadBool("ownership", "story_gate_copy", ownershipStoryGateCopy, path);
    ownershipNpcChatterCopy = ReadBool("ownership", "npc_chatter_copy", ownershipNpcChatterCopy, path);
    ownershipNearerSight = ReadBool("ownership", "nearer_sight", ownershipNearerSight, path);
    ownershipNearerPrey = ReadBool("ownership", "nearer_prey", ownershipNearerPrey, path);
    ownershipNearerIdle = ReadBool("ownership", "nearer_idle", ownershipNearerIdle, path);
    ownershipActivityCopy = ReadBool("ownership", "activity_copy", ownershipActivityCopy, path);
    ownershipCopyWeaponGate = ReadBool("ownership", "copy_weapon_gate", ownershipCopyWeaponGate, path);
    ownershipSwingAtHolder = ReadBool("ownership", "swing_at_holder", ownershipSwingAtHolder, path);
    ownershipShotFreesPartner = ReadBool("ownership", "shot_frees_partner", ownershipShotFreesPartner, path);
    ownershipOwnEffects = ReadBool("ownership", "own_effects", ownershipOwnEffects, path);
    ownershipCopyCameraNames = ReadBool("ownership", "copy_camera_names", ownershipCopyCameraNames, path);
    ownershipCopyCameraWatch = ReadBool("ownership", "copy_camera_watch", ownershipCopyCameraWatch, path);
    ownershipVentPassage = ReadBool("ownership", "vent_passage", ownershipVentPassage, path);
    ownershipOwnLookWatch = ReadBool("ownership", "own_look_watch", ownershipOwnLookWatch, path);
    ownershipCopyCameraGate = ReadBool("ownership", "copy_camera_gate", ownershipCopyCameraGate, path);
    ownershipScriptLockGuard = ReadBool("ownership", "script_lock_guard", ownershipScriptLockGuard, path);
    ownershipTensionMirror = ReadBool("ownership", "tension_mirror", ownershipTensionMirror, path);
    ownershipBurningWatch = ReadBool("ownership", "burning_watch", ownershipBurningWatch, path);
    ownershipNpcEyes = ReadBool("ownership", "npc_eyes", ownershipNpcEyes, path);
    ownershipTensionAlienMirror = ReadBool("ownership", "tension_alien_mirror", ownershipTensionAlienMirror, path);
    ownershipAwarenessMonitorMirror = ReadBool("ownership", "awareness_monitor_mirror", ownershipAwarenessMonitorMirror, path);
    weaponRelay = ReadBool("npc", "weapon_relay", weaponRelay, path);
    npcAttackPacingCopy = ReadBool("npc", "attack_pacing_copy", npcAttackPacingCopy, path);
    npcFloorJoeGrabs = ReadBool("npc", "floor_joe_grabs", npcFloorJoeGrabs, path);
    npcGrabWindow = ReadBool("npc", "grab_window", npcGrabWindow, path);
    npcKillToTheEnd = ReadBool("npc", "kill_to_the_end", npcKillToTheEnd, path);
    npcShowFinishingMove = ReadBool("npc", "show_finishing_move", npcShowFinishingMove, path);
    npcHeavyJoeGrabs = ReadBool("npc", "heavy_joe_grabs", npcHeavyJoeGrabs, path);
    npcPairedBeginJournal = ReadBool("npc", "paired_begin_journal", npcPairedBeginJournal, path);

    AIMP_INFO("config: enabled=%d mode=%s peer=%llu name=%s rate=%dHz markers=%d calib=%d transpose=%d",
              enabled, mode.c_str(), static_cast<unsigned long long>(peerSteamId),
              playerName.c_str(), sendRateHz, drawMarkers, drawCalibrationMarker, transposeViewProj);
    AIMP_INFO("config: skip_intro=%d model=%s", skipIntro, playerModel.c_str());
    AIMP_INFO("config: lobby=%d type=%s max=%d invite=%llu",
              lobbyEnabled, lobbyType.c_str(), lobbyMaxMembers,
              static_cast<unsigned long long>(inviteSteamId));
    AIMP_INFO("config: transport=%s udp=%s:%d peer=%s twin=%s headless=%d %dx%d block_saves=%d cap=%d",
              transport.c_str(), udpBind.c_str(), udpPort, udpPeer.empty() ? "-" : udpPeer.c_str(),
              twinInstance.empty() ? "off" : twinInstance.c_str(), twinHeadless, twinWidth, twinHeight,
              twinBlockSaves, twinFrameCapFps);
    // The render settings were the ones being reasoned about during the
    // occlusion hunt and the only ones NOT written to the log, which is how a
    // stale depth_func went unnoticed across several builds. They are cheap to
    // print and they settle "what was actually loaded" instantly.
    AIMP_INFO("config: scene_render=%d inject=%d occlude=%d depth_func=%s dummy=%d fake_peer=%d",
              sceneRender, sceneInjectIndex, occlude, depthFunc.c_str(),
              debugDummy, debugFakePeer);
    AIMP_INFO("config: hdr_encode=%d gbuffer_render=%d spec=%.2f rough=%.2f viewspace_n=%d",
              hdrEncode, gbufferRender, gbufSpecular, gbufRoughness, gbufViewSpaceNormals);
    AIMP_INFO("config: spawn identity=%s distance=%.2f template=%s handle=%s remote_appearance=%s remote_sound=%s",
              spawnIdentity.c_str(), spawnDistance, spawnTemplate.c_str(), spawnHandle.c_str(),
              remoteAppearance.c_str(), remoteSound.c_str());
    AIMP_INFO("config: ownership mode=%s own_damage=%d yaw_gate=%d", ownershipMode.c_str(), ownershipOwnDamage, ownershipYawGate);
    AIMP_INFO("config: second alien=%d everywhere=%d coop difficulty=%d", int(secondAlien), int(alienEverywhere), coopDifficulty);
    AIMP_INFO("config: spawn alien=%d delay=%ds entry=%s clear=%.0fm", spawnAlien, spawnAlienDelayS, spawnAlienEntry.c_str(), spawnAlienClearM);
    if (debugFakeCheckpointMismatch)
        AIMP_WARN("config: [debug] fake_checkpoint_mismatch=%d -- this instance's CHSV01 identity %s (test knob for the "
                  "host->client checkpoint transfer; native load bytes untouched)", debugFakeCheckpointMismatch,
                  debugFakeCheckpointMismatch == 2 ? "treats the save as absent" : "is perturbed");
    if (debugAdmissionReadyDelayMs)
        AIMP_WARN("config: [debug] admission_ready_delay_ms=%d stage=%s -- twin testbed only: this endpoint reaches that "
                  "admission point late (ignored unless AIMP_TWIN is set)", debugAdmissionReadyDelayMs,
                  debugAdmissionReadyDelayStage.c_str());
    if (debugHidingBaselineRefusals)
        AIMP_WARN("config: [debug] hiding_baseline_refusals=%d -- twin testbed only: the first peer hiding baseline(s) are "
                  "refused as if stale (ignored unless AIMP_TWIN is set)", debugHidingBaselineRefusals);
    if (debugDoorRequestRefusals)
        AIMP_WARN("config: [debug] door_request_refusals=%d -- twin testbed only: the host refuses each door's first "
                  "friend open request(s) as if its copy had not arrived (ignored unless AIMP_TWIN is set)", debugDoorRequestRefusals);
    if (debugToolRefusals)
        AIMP_WARN("config: [debug] tool_refusals=%d -- twin testbed only: the host refuses the friend's first hack/tool "
                  "completion(s) of a load (ignored unless AIMP_TWIN is set)", debugToolRefusals);
    if (debugLobbyDropMs)
        AIMP_WARN("config: [debug] lobby_drop_ms=%d -- twin testbed only: 2 s after gameplay admission the peer leaves the "
                  "session's membership view for that long, as a Steam lobby drop (ignored unless AIMP_TWIN is set)",
                  debugLobbyDropMs);
    if (debugAlienLockerSearchLearned)
        AIMP_WARN("config: [debug] alien_locker_search_learned=1 -- twin testbed only: the host's Alien starts having "
                  "learned to search an occupied cupboard (ignored unless AIMP_TWIN is set)");
    if (debugLootSeedOffset)
        AIMP_WARN("config: [debug] loot_seed_offset=%d -- twin testbed only: this endpoint writes the agreed loot seed "
                  "plus %d after each coordinated load (ignored unless AIMP_TWIN is set)", debugLootSeedOffset, debugLootSeedOffset);
    AIMP_INFO("config: read_profile_first=%d friend_comes_back=%d version_notice=%d session_saves=%d copy_fall_repair=%d copy_carry=%d auto_relaunch=%d delay=%ds cap=%d per %ds", readProfileFirst, friendComesBack, versionNotice, sessionSaves, copyFallRepair, copyCarry, autoRelaunch, relaunchDelayS, relaunchCap, relaunchWindowS);
    AIMP_INFO("config: checkpoint=%s join_image=%s level_exit=%s level_transition=%s copy_relocation=%d lift_relay=%d objective_mirror=%d level_parity=%d", checkpointSlot.c_str(), joinImage.c_str(),
              levelExit.c_str(), levelTransition.c_str(), copyRelocation, liftRelay, objectiveMirror, levelParity);
    AIMP_INFO("config: agent mailbox (aimp-agent status.json/npc-sync.json/request.txt) %s",
              agentFiles ? (debugAgent ? "on ([debug] agent=1)" : "on (twin testbed)") : "off (player build; [debug] agent=1 enables it)");
    // A relaunched child reconnects to the partner its parent was admitted
    // with (also after an F7 reload, which re-reads the INI values).
    // Before that: who this game is, when the file leaves it open ([net] mode = auto; net/role_policy.h).
    {role::Start start;start.mode=mode;start.alpha=multiplayerAlpha;start.lobby=lobbyEnabled;start.peer=peerSteamId;start.steam=transport=="steam";
     start.joinWord=relaunch_model::ContainsConnectLobby(GetCommandLineW());start.relaunchedAs=relaunch::RecordedRole();
     const auto r=role::Resolve(start);
     if(r.mode!=mode||mode=="auto")AIMP_INFO("config: this game is the %s ([net] mode = %s, %s)",r.mode=="host"?"host":"friend",mode.c_str(),r.why);
     mode=r.mode;multiplayerAlpha=r.alpha;lobbyEnabled=r.lobby;peerSteamId=r.peer;}
    relaunch::ApplyConfigOverrides(*this);
}

} // namespace aimp
