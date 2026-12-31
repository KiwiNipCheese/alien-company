#pragma once
#include <cstdint>
#include <string>

namespace aimp {

// Settings loaded from aimp.ini, which sits next to the mod DLL in the game
// folder. Everything has a safe default so a missing file still boots.
struct Config
{
    static Config& Get();
    void Load();

    bool        enabled              = true;
    bool        console              = false;   // allocate a debug console
    std::string playerName           = "survivor";

    // Networking -----------------------------------------------------------
    // "auto"   - started by Steam's "Join Game": client; any other start: host (net/role_policy.h). Config::Load
    //            puts host or client here: nothing else ever sees "auto"
    // "off"    - no networking, injection + camera readout only
    // "host"   - accept Steam P2P sessions from anyone who connects
    // "client" - connect to peer_steamid
    std::string mode                 = "off";
    uint64_t    peerSteamId          = 0;
    int         sendRateHz           = 40;
    // Two-player TECH_COMMS integration test: exact build/save load barrier,
    // full native peer input and shared NPC/door channels. Explicit opt-in.
    bool        multiplayerAlpha     = false;
    // After a death (or any restart-required end of a session that reached
    // gameplay), relaunch this game and reconnect to the same partner
    // (core/relaunch.h): at most relaunch_cap times per relaunch_window_s.
    bool        autoRelaunch         = true;      // [net] auto_relaunch
    bool        readProfileFirst     = false;     // [net] read_profile_first: before the mod's first load the game lists the account's saves and reads PROGRESSION, as after the press at the title (game/own_profile.h)
    bool        friendComesBack      = true;      // [net] friend_comes_back (friend): thrown out of a session it has played in, its game keeps running and asks for the host's world again (LoadChannelComeBack)
    bool        versionNotice        = false;     // [net] version_notice (host): a friend with another version of the mod is told so on both screens, and the host goes on waiting
    bool        sessionSaves         = true;      // [net] session_saves (host): a session begun with a mission save keeps its newest save in memory and loads that after a game over (save_guard::SessionBegin)
    bool        copyFallRepair       = true;      // [spawn] copy_fall_repair: the partner's body fell out of the level: floor and motion are given back (0: the friend leaves the session)
    bool        copyRides            = true;      // [spawn] copy_rides: on a platform the level moves (the small lift and the trolley of the last mission) the partner's body is carried by this game's own (game/together_policy.h Ride)
    bool        copyCarry            = true;      // [spawn] copy_carry: the partner's body falls while its owner does not: it goes with its owner (game/copy_drive_policy.h Carry; 0: the game's own fall)
    int         relaunchDelayS       = 6;         // [net] relaunch_delay_s: grace before relaunching (2..60)
    int         relaunchCap          = 3;         // [net] relaunch_cap (1..10)
    int         relaunchWindowS      = 600;       // [net] relaunch_window_s (60..7200)
    // Passive NPC replicas on a client (game/npc_ownership.h): hold every
    // replica's engine-owned byte spec+1F at 0 so it never runs its own
    // behaviour tree or applies local damage. Debug switch: 0 leaves it alone.
    bool        npcPassiveReplicas   = true;      // [net] npc_passive_replicas
    bool        fairGrab             = false;     // [net] fair_grab (host): the Alien's grab of the friend waits for what the friend sees late (net/fair_grab.h). Off until ten charges per setting are played
    bool        grabCountsWhenShown  = true;      // [net] grab_counts_when_shown (both): a grab kills the friend only when the friend's game shows it; else it is let go (net/grab_shown.h)
    bool        friendInVent         = true;      // [net] friend_in_vent (host): the Alien outside does not reach a friend that is in a vent, as in retail (net/grab_shown.h OutOfReach)
    bool        grabGlide            = false;     // [spawn] grab_glide: the Alien's picture glides to where it is set down for a grab (game/npc_glide.h). 0 = it jumps there
    bool        npcUnseenHarmless    = true;      // [net] npc_unseen_harmless (host): an NPC the friend's game does not show leaves the friend alone (game/npc_unseen_gate.h)
    bool        npcHostRuns          = true;      // [net] npc_host_runs (host): its own characters follow their level's scripts from the first moment, friend or not (npc_replica_ai.cpp); 0 = held until the friend is in, as before 0.10.38
    bool        heldPlayerSent       = true;      // [net] held_player_sent: a player whom its level holds is sent from its body all the same (game/held_source.h); 0 = silence until the level lets go, as before 0.10.39
    bool        npcHeldAgain         = true;      // [net] npc_held_again: a character the story still holds in its place gets back the animation that holds it (npc_held.h)
    bool        npcCutsceneActors    = true;      // [net] npc_cutscene_actors (client): characters without steering keep their own script (npc_cutscene_actor.h)
    // The older species-specific Alien channel (net/alien_channel.cpp:
    // its own lifecycle, controller drive and wire), which never passed
    // acceptance. Off: the Alien is an ordinary generic NPC (game/npc_kind.h);
    // the channel only begins the host's NPC perception of the remote player.
    bool        alienLegacyChannel   = false;     // [net] alien_legacy_channel
    // Host NPC pose cadence by distance to the client player and by motion
    // (net/npc_pose_rate.h): 20 Hz near and moving, down to 2.5 Hz for a far
    // idle pose. 0 sends every native capture (about 20 Hz) like before.
    bool        npcPoseRate          = true;      // [net] npc_pose_rate
    // Story/world volume triggers with two players (game/story_triggers.h, trigger_policy.h):
    // the host decides story volumes for both players and relays them (TRG1); presentation
    // volumes ignore the other player's copy. 0 = retail behaviour (the census still runs).
    bool        triggerPolicy        = true;      // [net] trigger_policy
    // Host-owned lift rides (game/lift_rides.h, LFT1): the friend's Lift_logic_Large buttons become
    // requests the host presses natively (its lift binds the copy as the presser), every host ride
    // is relayed with its riders and the client moves its own player with it; the lift cars'
    // In_lift volumes (trigger class L) pass the copy on the host so its lift counts and carries it.
    // Needs trigger_policy. 0 = retail (each machine's lift moves only its own player).
    bool        liftZoneReport       = true;      // [net] lift_zone_report (host): 0 = retail, a car stays shut at a floor whose zone the partner keeps loaded
    bool        liftRelay            = true;      // [net] lift_relay (live: lift_security_client/_together passed)
    // Host-decided story scenes (game/scene_relay.h, SCN1): a CAGEAnimation whose start an NPC command
    // chain reaches (scene_catalog.h "host": M07_Scene01) starts on the host and is relayed; the client
    // starts its own copy of the scene natively. Each machine's camera outputs pass only where its own
    // player led the scene or stands near the leader. Its gate volume (class SS) passes either player.
    // Needs trigger_policy. 0 = retail (only the host's own player can lead it; the client never plays it).
    bool        sceneRelay           = true;      // [net] scene_relay (live: m07_scene_client/_host passed)
    bool        sceneGather          = true;      // [net] scene_gather: a story scene pulls in the other player too (live: m07_scene_gather_client/_host passed)
    std::string sceneTogether        = "1";       // [net] scene_together: scenes that go one way only bring the other player along (src/game/together.h): 1 in every level, 0 nowhere, or the levels by name ("ENG_TOWPLATFORM,SCI_ANDROIDLAB"; beat_policy.h TogetherIn)
    bool        talkEither           = false;     // [net] talk_either: the friend alone starts the reception Joe's talks of mission 7 too (beat_no_entry_client; no game yet)
    bool        exitWaitsForScene    = true;      // [net] exit_waits_for_scene: the host's exit does not take a scene away under the friend (src/game/exit_waits.h; m02_fall_exit_first)
    // Host-decided story beats that no volume starts (game/beat_relay.h, BTR1): NPC callbacks (tasks, commands,
    // conversations, kills) and device outcomes (the comms keyboard, the minigames, story terminals, the CCTV console, lift
    // calls; beat_catalog.h). The host's are relayed and fired once in the client's own script; the client's own device
    // outcome is asked of the host first. 0 = retail (each machine's script runs on what happens there, so the
    // friend's stops at the first NPC callback).
    bool        beatRelay            = true;      // [net] beat_relay (live: all six beat_* passed)
    // A button or a device only ever moves the player who uses it (game/beat_policy.h Holds): the partner's use runs here without the
    // steps that would play an animation on this player, lock its controls or take its view. 0 = it takes both, as until 0.10.14.
    bool        beatOwnPlayer        = true;      // [net] beat_own_player
    bool        sharedMoments        = true;      // [net] shared_moments (the host's counts): an explosion or a quake that a player walks into comes for both at once (game/beat_policy.h Moment)
    bool        wayWaits             = true;      // [net] way_waits (both): a way that shuts behind the first player (a tram car, the reactor of the Solace) stays open until nobody is left inside (game/way_waits.h)
    bool        ownDeaths            = true;      // [net] own_deaths (both): a friend its own level's script has killed (a train, mission 18) tells the host and goes down there (game/own_death.h)
    bool        endingTogether       = true;      // [net] ending_together (both): the campaign's last scene: a prompt one of the two passes counts for both, nobody dies of it alone, and the credits are no game over (game/ending_policy.h)
    bool        clockGameOver        = true;      // [net] clock_game_over (both): the Solace's clock kills nobody alone: it is the one game over of both, and gives two who are apart more time (game/death_clock.h)
    uint32_t    friendActs           = 33;        // [net] friend_acts (both): acts of the friend the story hears of (game/friend_acts.h), by group
    bool        exitPress            = true;      // [net] exit_press (both): the friend's press on a level's lift or train runs the host's own from there on
    // Cutscene movies watched together (game/movie_relay.h, net/movie_sync.h, MOV1): the host decides when a
    // .usm movie starts (a client whose own script reaches one asks for it), both games play it, either player's
    // skip ends it for both, and both scripts take the same end. Session deadlines stand still meanwhile.
    // 0 = retail (a movie plays only where a script started it and halts that game's world alone).
    bool        movieRelay           = true;      // [net] movie_relay (live: movie_* and movie_after_minigame_client passed)
    // Host-decided objectives and mission number (game/objective_mirror.h, OBJ1): the host sends its
    // objective list (primary + ten subs, the retail state at [[12F0C88]+44]+2DB4) and Global
    // MissionNumber on change and every 2 s; the client applies them through the retail objective
    // setters, so its HUD follows the host's and its own script's objective writes are undone.
    // 0 = retail (each machine's objectives follow its own script).
    bool        objectiveMirror      = true;      // [net] objective_mirror (live: objective_sync_client/_rejoin passed)
    // Co-op pause (net/pause_sync.h): the pause menu, the Steam overlay or a fullscreen
    // focus loss on either game pauses both, and every session deadline excludes the
    // paused span (the mod's GetTickCount, core/session_clock.h). 0 = retail: a pause
    // stops only that game and a long one can end the session. Default 0 until a live
    // twin pass (scenarios pause_host / pause_client set it).
    bool        pauseSync            = true;      // [net] pause_sync (live: pause_host/pause_client passed)
    bool        mapKeepsRunning      = true;      // [net] map_keeps_running: the map and the other screens do not stop the world while a partner is connected (game/running_screens.h); 0: the map pauses both
    // The friend's hack/tool completion refused by the host (or expired before the host could apply it)
    // refuses that one action and keeps the tool channel (net/tool_channel.cpp, game/tool_native.cpp);
    // the door stays locked on both machines and can be hacked again. 0 = the historic hard fail of the
    // channel (tool_completed_action_rejected_by_host). Default 0 until a live twin pass (scenarios
    // hack_client / hack_hub_client set it).
    bool        doorPredict          = true;      // [net] door_predict: the friend's own open of an unlocked door starts at once
    // Less waiting. Each one off is the behaviour of 0.10.20.
    bool        evenSendRate         = true;      // [net] even_send_rate: send_rate_hz as named (net/frame_window.h NextDue)
    bool        adaptiveDelay        = true;      // [net] adaptive_delay: NPCs are shown as soon as their samples allow (net/playback_delay.h)
    bool        npcNewsAtOnce        = true;      // [net] npc_news_at_once (host): an NPC's blow, death or grab goes out in its own frame
    bool        pickupAtOnce         = true;      // [net] pickup_at_once (both): the friend takes its own loot without asking the host
    int         edgeCatchUpMs        = 120;       // [net] edge_catch_up_ms: the partner's presses this late catch up, never around the trigger (400 until 0.10.20)
    bool        toolRefusalRecover   = true;      // [net] tool_refusal_recover (a refused hack never ends the tools feature)
    // Host-owned Rewire toggles (game/rewire_relay.h, RWR1): the friend's Rewire UI toggle (the UI events 3/4 on a
    // RewireSystem and its RewireLocation) is refused on its machine and sent as a request; the host checks it (the
    // system and location resolve, the power budget) and applies it through the same native handlers, so the
    // system's on/off outputs (cameras, lights, smoke, alarms, door power) fire; every toggle the host's handler
    // applied (its own UI or a friend's request) is relayed and applied the same way on the client. Script writes
    // (turn_on/turn_off_system) stay each machine's own. 0 = retail: a toggle changes only that player's game.
    bool        rewireRelay          = true;      // [net] rewire_relay (live: rewire_host/rewire_camera_client passed)
    // The doors of loot containers move for both when one player opens one (game/container_doors.h, CNT1). Loot, prompts and "emptied" stay
    // each player's own. 0 = retail: the partner searches a shut cupboard.
    bool        containerDoors       = true;      // [net] container_doors
    // The Alien's trap in a ceiling vent warns and takes both players (game/vent_ambush.h, VAM1). 0 = the drool is seen by the host alone, and the vent
    // takes only the player the Alien hunts.
    bool        ventAmbush           = false;     // [net] vent_ambush
    // While a device (save station, terminal, keypad, Rewire box, lever, crank, ...) holds one player, the other's press on its prompt is
    // refused (game/device_in_use.h, DIU1). Off on either machine is off for both. 0 = both can start using it.
    bool        deviceInUse          = true;      // [net] device_in_use
    // A recording one player plays at a terminal or a recorder is heard by both (game/shared_recordings.h, REC1).
    bool        shareRecordings      = false;     // [net] share_recordings
    // One player hands the other an item (game/give_item.h, GIV1): a key, or the pad's use button held while looking at the partner.
    bool        giveItems            = false;     // [net] give_items
    int         giveKey              = 'G';       // [net] give_key: a letter or a digit
    bool        givePad              = true;      // [net] give_pad
    // Per-level parity data outside TECH_COMMS (game/level_scripts.h): the active level's generated
    // trigger classes, story gates and lift catalog (tools/trigger-manifest), its traversal instances
    // and its identity composite (src/game/levels/*.inc). TECH_COMMS always uses its own tables.
    // 0 = every other level runs those systems retail, as before the tables were per level (empty
    // trigger/gate/lift tables, no traversal replay, the copy's synthetic pair). Default: the
    // hub scenarios (hide_hub_client, trigger_census_hub, ladder_hub) passed live.
    bool        levelParity          = true;      // [net] level_parity
    bool        flashback            = true;      // [net] flashback: 0 = co-op ends at the exit to LV-426, as up to 0.10.26
    // Session guards.
    // [net] checkpoint (older key checkpoint_slot; checkpoint wins): which save
    // a load cycle uses. "auto" (default) = the save manager's current slot (the
    // newest save, or the one written last in this session); "0"/"1" pin
    // CHSV00/CHSV01 (the twin testbed pins 1); "MSSVnn" = that mission-start
    // save, served through the CHSV01 slot load (game/checkpoint_slot.h).
    std::string checkpointSlot       = "auto";
    // [net] join_image: what a host serves a joining client.
    //   auto (default): a host already playing a level keeps it and serves a
    //     fresh in-memory image of its live world (game/fresh_checkpoint.h);
    //     only the client loads (late join, rejoin after a client death or
    //     crash). A host at the title screen loads with the client as before.
    //   file: always the CHSV file, both load (the pre-2026-12 barrier only).
    std::string joinImage            = "auto";
    // [net] death_rejoin (experimental, default off): a client's death retires
    // only its copy on a host that keeps its world, and the relaunched client
    // rejoins. Off: a client death ends the session on both (0.9.6). The dead
    // copy's native retirement does not complete yet.
    bool        deathRejoin          = true;      // live: death, attack, alien_kill_natural, alien_hide_kill, client_crash_rejoin, rejoin_host_hidden passed
    // [net] rejoin_inventory (host, default off until a live pass): a friend
    // joining a running world again (death or crash rejoin, image carry) gets a
    // fresh image whose inventory is its own newest one, as the host's copy of
    // it last had it, not the host's (game/rejoin_inventory.h). Off: the image
    // carries the host's inventory (the friend takes the host's items).
    bool        rejoinInventory      = true;      // live: rejoin_inventory_client passed
    // [net] friend_items_with_save (host, needs rejoin_inventory): what the friend had is kept with every save of this host, on this PC
    // (aimp-friend-items), and after a load of that save the friend has it again (game/friend_saves.h). Off: its newest things, as before 0.10.33.
    bool        friendItemsWithSave  = true;
    // [net] spectate (both games, default off until a live pass): a player's lethal outcome while its partner
    // is up downs it instead: it watches the partner through the retail free camera and comes back beside it
    // when its partner uses a save station (spectate_station, both games), or after spectate_return_s seconds at the
    // latest, with half its health (game/spectate.h); a friend's use of a station saves the host's game. The second player's death, the
    // scripted game over and an authored hiding kill stay deaths. The host decides; the client follows.
    bool        spectate             = false;     // [net] spectate
    bool        arrivalProtected     = true;      // [net] arrival_protected (host): nothing hurts or hunts a friend that comes in until it plays, and 3 s more (game/spectate_policy.h Arrival)
    int         spectateReturnS      = 0;         // [net] spectate_return_s: up again by itself after so many seconds; 0: never (a save station or Ctrl+F9)
    // Copies for finding bugs (net/share_channel.h), in aimp-share beside the game. saves: this PC keeps copies of the host's saves, and
    // a host sends them to its friend. logs: this game's own logs go to the partner's PC. Read on the side whose files they are.
    bool        shareSaves           = true;      // [share] saves
    bool        shareLogs            = true;      // [share] logs
    bool        spectateStation      = true;      // [net] spectate_station
    bool        afterKill       = true;           // [net] after_kill: what a kill leaves behind without a death is cleaned (game/after_kill.h)
    int         stationPauseS   = 5;              // [net] station_pause_s: seconds a save station stays red for the player who used it; 90 = the game's own pause (game/after_kill.h)
    bool        restoreWait     = true;           // [net] restore_wait: a load does not wait 40 s for zones that were loaded for the partner (game/restore_wait.h)
    bool        standUpInside = false;            // [net] stand_up_inside: back on its feet where it fell when a door has shut its partner out (game/stand_inside_policy.h)
    bool        spectateFreeLook = false;         // [net] spectate_free_look: a downed player turns the view freely, Space: its partner's eyes (game/spectate_watch.h)
    bool        reviveMedkit = false;             // [net] revive_medkit: hold use beside the downed partner for 6 s, one medkit
    bool        spectateLevelView = true;         // [net] spectate_level_view: a downed player gets up with a level view, whatever it did with mouse and stick meanwhile
    bool        spectateDevices = true;           // [net] spectate_devices: a lethal blow at a save station, terminal, lever, ... downs like any other (host); 0 = it kills
    // [net] arrival_spread (host, default off until a live pass): in a barrier
    // where both load (the first admission, a carried level transition) the host
    // picks a point beside itself once its own load is done and the client stands
    // there before it reports Loaded (game/join_arrival.h, as a joining client
    // does); load_wire Spread. Off: both stand on the checkpoint's spawn point.
    bool        arrivalSpread        = true;      // live: admission_spread passed
    // [net] level_exit: what a scripted level change (CATHODE SwitchLevel at
    // the request_next_level choke point 39A650) does while connected.
    //   end_session (default): refuse the switch, end co-op cleanly for both
    //     players, no automatic relaunch (the level-exit save is already written)
    //   hold: refuse the switch and keep the session (diagnostic)
    //   allow: pass it through (pre-2026-12 behaviour: uncoordinated load)
    std::string levelExit            = "end_session";
    // [net] level_transition: what a connected HOST's level exit does
    // (game/level_exit_policy.h Transition).
    //   end: level_exit above decides (end_session concludes both)
    //   carry: both players switch to the destination together and are
    //     admitted again there (net/load_channel.cpp transition cycle); a
    //     destination that is not a session level falls back to end
    //   image: only the host switches (its own native exit); the client then
    //     loads a fresh in-memory image of the host's new world (the rejoin
    //     path), so both share the host's mission state, and arrives beside
    //     the host. The default (twins level_tour, level_exit_lift,
    //     level_exit_lift_client, image_crash_rejoin, level_carry_image_steamlike).
    // [net] wait_for_friend (host): 1 = after a level change by image this world stands still until the friend has loaded it,
    // 2 = also when a friend joins a host that is already playing, 0 = it plays on. wait_for_friend_s: at most this long.
    int         waitForFriend        = 1;
    int         waitForFriendS       = 180;
    int         leftPartnerS         = 20;        // [net] left_partner_s (host): the partner's body goes after so much silence once Steam says it left the lobby (net/peer_latch.h); 60: as while it is there
    std::string levelTransition      = "state";
    bool        copySteer            = true;      // [net] copy_steer: the walking copy is steered towards its owner's path (full_player_remote_policy.h Steer)
    bool        copyHolds            = true;      // [net] copy_holds: the copy takes up its owner's held buttons again after a correction (HoldsAgain)
    bool        copyFollowsBusy      = true;      // [net] copy_follows_busy: the partner's body walks on while its hands reload or use an item (copy_hands.h)
    bool        copyFollowsScene     = false;     // [net] copy_follows_scene: ... and through a scene both players are in, whose animation it cannot show. Not proven yet
    // [net] copy_drive: what moves the partner's walking body: input = its owner's replayed stick (positions only steer it), position = its
    // owner's positions (game/copy_drive.h). copy_drive_delay_ms: shown this long after they were taken; copy_drive_ahead_ms: after the newest
    // sample it goes on at most this long.
    std::string copyDrive            = "position";   // the copy is hardly ever put back with it
    int         copyDriveDelayMs = 40;
    int         copyDriveAheadMs = 80;
    // "Look there": a mark for both players (src/net/ping.h).
    bool        ping                 = false;      // [net] ping
    std::string pingKey              = "t, mouse3"; // [net] ping_key: letters, digits, f1..f12, mouse3..mouse5
    std::string pingPad              = "dpad_up"; // [net] ping_pad: free in the game's own layouts
    bool        pingSound            = true;      // [net] ping_sound
    // [net] level_together (client, with level_transition = image): the client enters the next level itself while the host does,
    // and loads the host's image into the level it already has (7-8 s instead of 24-29, scenario reload_timing).
    bool        levelTogether        = true;
    // [net] short_loading_screen: in a session the game's loading screens do not stay up for 5 s each when the level is there sooner
    // (game/loading_screen.h).
    bool        shortLoadingScreen   = true;
    // [net] arrival_cover (client): from its own arrival in the next level until it stands beside the host the picture is covered and
    // that world, which the host's image replaces, stands still (net/arrival_cover.h). arrival_in_image (host): the friend's place
    // beside the host is written into the image, so it appears there instead of being moved there after its load.
    bool        arrivalShownEarly    = true;      // [net] arrival_shown_early: one load: the friend's picture comes back when it stands at its place
    bool        imageDatagrams       = true;      // [net] image_datagrams: the host's image as paced datagrams (net/image_stream.h)
    bool        levelWarm            = true;      // [net] level_warm: the files of the next levels are read in advance (game/level_warm.h)
    bool        arrivalCover         = true;
    bool        arrivalInImage       = true;
    // [net] level_state (both games the same): off, shadow = at a level change the friend also takes over what a level keeps from the last
    // one before its own first load, and afterwards only the log says whether that one load would have been right (net/level_state.h).
    // auto: shadow in twin runs, off otherwise.
    std::string levelState           = "auto";
    // [net] one_load_levels (host, with level_transition = state): known = the levels net/level_state.h lists, all = every session level.
    std::string oneLoadLevels        = "known";
    // [net] picture_check: a picture of another level is never restored into the level entered (game/mission_picture.h). 0: the game as it is.
    bool        pictureCheck         = true;
    // [net] host_death_rejoin (host, needs spectate): both down, or the host dying inside a cupboard, loads the host's last save inside
    // the running game and the friend joins it there (spectate_policy.h GameOver, load_channel.cpp LoadChannelReloadBegin). Live: both_down_game_over, host_death_client_rejoins.
    bool        hostDeathRejoin      = true;      // [net] host_death_rejoin
    std::string playerSwapMode       = "local";   // [net] player_swap_mode: local (both games replace their own player in their running world; net/local_swap.h) | image (the friend loads the host's)
    bool        playerSwap           = true;      // [net] player_swap: clothes and space suits wait until the copy is retired (game/player_swap.h)
    // [net] copy_relocation: re-place the other player's copy once, beyond the
    // ordinary 8 m correction envelope, after a native relocation (lift ride,
    // scripted teleport) moved its owner or the copy itself.
    bool        copyRelocation       = true;

    // Transport ------------------------------------------------------------
    // "steam" - ISteamNetworking P2P (production; needs two Steam accounts).
    // "udp"   - plain UDP between two instances on one PC or a LAN. Used by the
    //           twin testbed so the whole connected path runs without a second
    //           PC. Peer identities are synthetic (see net/transport.h).
    std::string transport            = "steam";
    std::string udpBind              = "127.0.0.1";
    int         udpPort              = 27150;
    std::string udpPeer;                          // "127.0.0.1:27151"

    // Twin testbed ---------------------------------------------------------
    // Two local game instances driven by tools/twin.py. Everything here is
    // inert unless [twin] instance is set; production installs never set it.
    std::string twinInstance;                     // "host" | "client" | "" (off)
    bool        twinHeadless         = false;     // hidden window, focus spoof, no physical input, muted
    int         twinWidth            = 640;
    int         twinHeight           = 360;
    bool        twinBlockSaves       = true;      // never write Steam cloud saves from a testbed
    int         twinFrameCapFps      = 30;        // 0 = uncapped

    // Steam lobby ----------------------------------------------------------
    // A real Steam lobby makes the session visible to friends: Steam shows a
    // "Join Game" option next to your name, and invites work through the
    // normal overlay. It is also how peers exchange SteamIDs automatically.
    bool        lobbyEnabled          = false;
    std::string lobbyType             = "friends"; // private|friends|public|invisible
    int         lobbyMaxMembers       = 4;
    uint64_t    inviteSteamId         = 0;         // auto-invite this friend on creation

    // Game tweaks ----------------------------------------------------------
    // Skip the ~30s of unskippable AMD / Creative Assembly / Fox idents at
    // startup. No game file is modified; see game/intro_skip.cpp.
    bool        skipIntro            = true;
    bool        spawnGuard           = true;      // [game] spawn_guard (both): a character is only promised a place that no other one has been promised (game/spawn_guard.h)

    // Rendering ------------------------------------------------------------
    bool        drawMarkers          = true;
    bool        drawCalibrationMarker = false;
    bool        transposeViewProj    = false;

    // [render] partner_marker: a small see-through locator above the bound
    // partner's eye position, drawn over the finished frame (Present) whatever
    // draw_markers says; the native copy is the partner itself. Only beyond
    // partner_marker_min_m, fading in over 3 m and dimming with distance
    // (render/partner_marker.h). Default off: Alien: Isolation is a horror game.
    bool        partnerMarker        = false;  // a matter of taste, not of testing: passes live (partner_marker)
    bool        hudNotices           = true;   // [render] hud_notices: the line of text when a player is down or reconnects
    float       partnerMarkerMinM    = 8.0f;   // [render] partner_marker_min_m
    float       partnerMarkerAlpha   = 0.35f;  // [render] partner_marker_alpha_pct / 100

    // Character model for remote players, relative to the mod DLL.
    // Produced by tools/cathode_extract.py from the game's own data.
    std::string playerModel          = "player.aimpmesh";

    // Occlude remote players against the game's own depth buffer, so someone
    // behind a wall is actually hidden. Turn it off to see peers through
    // geometry, which is useful when checking that replication works at all.
    // Draw remote players during the game's own scene pass rather than over
    // the finished frame. This is what makes occlusion possible at all -- by
    // Present the depth buffer has been cleared, so a depth test there can only
    // fail everywhere or pass everywhere.
    // Now OFF by default. Drawing inside the scene pass was the only way to
    // get a hardware depth test, but it drags in that stage's RGBM colour
    // encoding and, worse, the game's temporal AA -- which blends our geometry
    // against frames it was never in, producing ghosting, see-through
    // characters, and a picture that differs between what the eye averages and
    // what a screenshot catches. We now copy the depth buffer there instead
    // and draw over the finished frame, testing that copy in our own shader.
    bool        sceneRender          = false;

    // Which render-target change to inject our drawing at.
    //   -1  auto: the first time the game leaves its full-res colour+depth pair
    //   >=0 inject at exactly this transition index within the frame
    //
    // The right moment is engine-specific and there is no way to reason it out
    // from outside, so this is a scrubber: step it with PageUp/PageDown in game
    // until remote players are correctly hidden by walls.
    // 117 was measured from an F4 frame dump: the main scene pair
    // (rtv 09493740 / dsv 09493540, 1920x1080) is bound at changes 96..116,
    // and the post-processing chain takes over from 117.
    // Back to auto. Index 117 was chosen when the scene depth was being
    // identified by resolution, which picked the wrong (empty) buffer; with
    // the format check the automatic choice lands on the populated one.
    int         sceneInjectIndex     = -1;

    bool        occlude              = true;

    // Encode our colours as RGBM when drawing into the scene pass. That target
    // is not a plain colour buffer: the decoder recovers rgb * range * alpha,
    // so a straight write of an ordinary RGBA colour asks for something several
    // times brighter than white and comes out as a glowing blob. Turn off to
    // compare against the raw write. F12 toggles it in game.
    bool        hdrEncode            = true;

    // Opacity of remote players, 0..1. Solid by default: they are characters in
    // the world, not an overlay. Turn it down to see through them while
    // checking positions.
    float       playerAlpha          = 1.0f;

    // --- deferred (G-buffer) rendering ------------------------------------
    // CATHODE is deferred: its geometry pass fills four BGRA8 targets and a
    // later pass lights them. Writing remote players into those targets gets
    // them lit by the game's own code -- correct shadows, spotlights, fog and
    // tonemapping -- instead of us imitating any of it.
    bool        gbufferRender        = true;

    // Material values written into rt3, taken from the modal values measured in
    // a captured frame (R specular, G roughness, B constant 1, A ~0.22). They
    // put our surface in the same response range as the room around it.
    float       gbufSpecular         = 0.66f;
    float       gbufRoughness        = 0.44f;
    float       gbufMatAlpha         = 0.22f;
    float       gbufEmissiveAlpha    = 0.5f;

    // rt1 holds normals as n*0.5+0.5. The floor reads green in a captured
    // frame, which is consistent with world space; if lighting swims as the
    // camera turns, it is view space instead and this flips it.
    bool        gbufViewSpaceNormals = false;

    // Depth comparison used for that test. Some engines use a reversed depth
    // range; if occlusion comes out inside-out -- players visible ONLY through
    // walls -- switch this to "greater".
    //
    // Measured, not assumed. Standing against a door, the scene depth buffer
    // reads 0.886 .. 0.909 with the centre at 0.898. Under a standard D3D
    // projection with a ~0.1 near plane that is geometry 0.88 .. 1.10 m away --
    // exactly a door slab at arm's length. Under reverse-Z the same door would
    // read ~0.1, and 0.898 would mean geometry 5 cm from the eye.
    //
    // So the main camera is STANDARD Z (near = 0, far = 1) and the test is
    // "less". The earlier "greater" came from reading
    // Spotlight0_ReverseZPerspective = 1.0 out of CbDefaultPSC -- that is the
    // SPOTLIGHT's shadow projection, which really is reversed (its 2048^2
    // R32 map spans 0.32 .. 0.98), and says nothing about the main view.
    std::string depthFunc            = "less";

    // Debug ----------------------------------------------------------------
    // Spawns a synthetic peer that walks a circle around you. Exercises the
    // entire remote-player path -- state, interpolation, rendering -- without
    // needing a second machine.
    bool        debugFakePeer        = false;

    // A stationary dummy ahead and to your right, clear of the NPC spawn point.
    // Unlike the orbiting ghost this holds still, which is what you want when
    // checking the model itself -- proportions, facing, rig, materials. It
    // works at the main menu, where the camera never moves.
    bool        debugDummy           = false;

    // Twin testbed: force the host->client checkpoint transfer although both
    // instances read the same Steam Cloud CHSV01. Only this instance's own
    // identity copy is affected, never the bytes the native loader reads.
    //   0 off   1 perturb one byte before hashing   2 treat CHSV01 as absent
    // Set it on the client; a host with it set refuses to serve.
    int         debugFakeCheckpointMismatch = 0;
    bool        debugFakeVersion = false;     // [debug] fake_version (twin only): this PC's DLL counts as another version of the mod

    // Twin testbed only (inert unless AIMP_TWIN is set): hold this endpoint at
    // one admission point for N ms after it would otherwise pass it, so the two
    // twins reach admission seconds apart like two real PCs. Stage: native
    // (default; player admission readiness and every channel Prepare after
    // it), ingress (connected ingress after the load barrier) or load (the
    // load barrier's Loaded report). See net/admission_skew.h.
    int         debugAdmissionReadyDelayMs = 0;
    int         playerRefuseEvery = 0;   // [debug] player_refuse_every (twin only): every Nth new edge or equipment revision of the peer is refused once
    int         pairedEndDrops       = 0;         // [debug] paired_end_drops (twin client): this many ends of a grab never reach the replica attacker
    bool        debugSceneBodyRule = true;        // [debug] scene_body_rule (twin only): 0 = a scene that takes the body of the player who did nothing, without its release, as before 0.10.32
    bool        debugCopyIdentity = true;         // [debug] copy_identity (twin only): 0 = the copy gets no script identity, as in the levels without an identity composite
    bool        debugEngineGuards = true;         // [debug] engine_guards (twin only): 0 = retail's own races (game/ui_thread.h, game/grab_partner.h), for the comparison run
    int         debugUiThreadStartMs = 0;         // [debug] ui_thread_start_ms (twin only): between the order for that thread and the mark that it runs
    int         debugUiThreadHoldMs = 0;          // [debug] ui_thread_hold_ms (twin only): the loading screen's thread stays that long at the user interface each time (a full CPU)
    bool        debugHeldTrace = false;           // [debug] held_trace (twin only): what the characters a level holds in place do (game/npc_held.h)
    bool        debugAlienStepTrace = false;      // [debug] alien_step_trace (twin only): aimp-agent\step-trace-alien.csv, every footfall, sound and frame of the Aliens here
    bool        debugStepBankFailed = false;      // [debug] step_bank_failed (twin only): a step bank whose load failed is not asked for again, as before 0.10.29
    bool        debugCopyAnimationHang = false;   // [debug] copy_animation_hang (twin only): the copy's stopped animations are not ended for it, as before 0.10.7
    bool        playerKeys = true;                // [debug] player_keys: Ctrl+F5 to Ctrl+F9 for a player who is stuck (game/player_keys.h)
    bool        debugHotkeys = false;             // [debug] hotkeys: the development keys (F1-F12, letters, digits, numpad). Off: they do nothing
    bool        playerNoResend = false;  // [debug] player_no_resend (twin only): as before 0.10.4, a refused one is never sent again
    bool        debugAlienRemotePerception = true;   // twin measurement: false keeps the host NPCs' native sight on the local player only
    bool        debugAlienIgnoreRemotePlayer = false; // twin measurement: a local Alien never takes the remote player's copy as candidate/enemy
    bool        debugAlienIgnoreLocalPlayer = false;  // twin measurement: a local Alien never takes this process's own player as candidate/enemy
    unsigned    debugAlienHintMs = 0;   // tests: the hold and the turn of alien_hint_turn.h in ms; 0 = as shipped
    unsigned    debugNpcNeverBind = 0;                // twin only (client): the NPC of this script pair (the pair's second number, hex) is bound to nothing here
    unsigned    debugNpcRefuseFirst = 0;              // twin only (client): the first body here of this script pair is refused like the Joe (npc_takeover.h)
    bool        debugNpcIgnoreRemotePlayer = false;   // twin only: no NPC this host simulates takes the remote player's copy as candidate/enemy
    bool        debugNpcIgnoreLocalPlayer = false;    // the same for this process's own player
    bool        debugAlienLockerSearchLearned = false; // twin only: the host's Alien starts having learned to search an occupied cupboard (player_hiding_kill_native.cpp LearnLockerSearch)
    bool        debugSecondAlienGuard = true;     // twin only: 0 = the second Alien is saved and loaded like any character (game/second_alien.h)
    std::string debugAdmissionReadyDelayStage = "native";
    // Twin testbed only: refuse the first N peer hiding baselines as if a stall
    // aged them (exercises the Refused/re-capture path live).
    int         debugHidingBaselineRefusals = 0;
    // Twin testbed only: the host refuses each door's first N friend open
    // requests of a load as if its copy had not arrived (net/door_retry.h).
    int         debugDoorRequestRefusals = 0;
    // Twin testbed only: the host refuses the friend's first N hack/tool completions of a load
    // (net/tool_channel.cpp; recovered only with [net] tool_refusal_recover).
    int         debugToolRefusals = 0;
    // Twin testbed only: 2 s after gameplay admission, hide the peer from the
    // session's membership view (and, on a client, the host authority) for this
    // many ms, as a Steam lobby drop would (net/peer_latch.h must cover it).
    int         debugLobbyDropMs = 0;
    // [debug] hiding_told (twin testbed only), for this machine's own hiding: 0 as it is; 1 told as a place the catalogue does not
    // know; 2 not told at all, as HAB_AIRPORT's cupboards were for a while.
    int         debugHidingTold = 0;
    // Seconds between "link:" lines in aimp.log (round trip, clock offset and
    // drift, Steam P2P session state, traffic); 0 turns them off.
    int         linkStatsS = 15;
    // Twin testbed only (inert unless AIMP_TWIN is set): this endpoint writes
    // the load barrier's agreed loot seed plus N into the native GC item pool,
    // so the twins (one clock) roll loot like two PCs that never agreed on a
    // seed. See game/loot_seed.h.
    int         debugLootSeedOffset = 0;
    // [debug] movie_missing (twin testbed only): opens of a file whose path ends in this name answer "not found"
    // (game/intro_skip.cpp), as on a PC whose cutscene movie is missing. Scenario movie_missing_client.
    std::string debugMovieMissing;
    // Twin only: force the director's dynamic-dialogue switch (world+5C byte 0, script-toggled
    // and off at CHSV01 except event 21h) on, so squad barks pass 2DF220's own gate (npc_voice.cpp).
    bool        debugNpcDynamicDialogue = false;

    // [debug] agent: the developer mailbox in aimp-agent\ (status.json every
    // 100 ms, npc-sync.json every second, request.txt commands) outside the
    // twin testbed. A player build leaves it off: building and atomically
    // rewriting ~30-60 KB of JSON ten times a second costs ~1-1.5 ms of the
    // Present thread per publish, and the command file is local control.
    bool        debugAgent           = false;
    // Derived at Load: debugAgent, or the twin testbed (AIMP_TWIN), whose
    // harness, play mode and relaunch adoption read and command it. Without
    // it, steady-state diagnostic log summaries run at most every 30 s
    // (core/log.h DiagnosticPeriodMs).
    bool        agentFiles           = false;
    // [debug] npc_draw_checks: 0 never, 1 in short windows, 2 at every draw (game/npc_pose_native.h NpcPoseSetDrawChecks).
    // Not set: 1 with the developer files, else 0.
    int         debugNpcDrawChecks   = 0;

    // Watch every constant buffer the game maps and report which ones look like
    // a skinning bone-matrix palette. Diagnostic only; costs a little per frame.
    bool        scanBoneBuffers      = false;
    float       dummyDistance        = 2.5f;
    float       dummySideOffset      = 4.0f; // metres to the camera's right

    // Seconds of playback delay used when interpolating remote poses. One
    // send interval is the useful minimum.
    float       interpDelay          = 0.1f;

    // Fields to write on the nearest NPC when the poke key is pressed, as
    // "offset=value" pairs. Used to test what marks a Character as the player.
    std::string pokeFields;

    // Draw a marker on every character in the level. Makes the entity work
    // observable rather than inferred from log distances.
    bool        showCharacters       = false;

    // Extra-NPC spawn test (Num6/Num7). "fresh" gives the body a script pair no
    // level entity owns; "reuse" keeps the template's pair, which redirects that
    // Joe's script binding -- for comparison only.
    std::string spawnIdentity        = "fresh";
    float       spawnDistance        = 2.5f;
    std::string spawnTemplate        = "ANDROID";   // character type name to clone; empty = any NPC
    // "drop" clears the entity handle so the manager instantiates a fresh
    // entity for the clone from the composite id (the engine's own path for
    // characters without saved handles). "keep" reuses the template Joe's
    // entity, which shares its transform proxy: flicker, no collision.
    std::string spawnHandle          = "drop";
    // Appearance of the native THE_PLAYER body this process builds for the
    // other player (and for spawn-player-copy). See game/full_player_appearance.h.
    //   auto         - default: taylor when this PC has the
    //                  Taylor-appended TECH_COMMS COMMANDS.PAK (TaylorArchive) and
    //                  her display is registered, else ricardo (stock data), else
    //                  first_person. A friend without the Taylor package sees Ricardo.
    //   first_person - the captured player recipe (RIPLEY_FP torso, no head)
    //   taylor       - DisplayModel:TAYLOR + TAYLOR skeleton, player anim set kept
    //                  (twin admission/full/soak pass, screenshots show
    //                  a full body with a head)
    //   ricardo      - DisplayModel:RICARDO + RICARDO skeleton, player anim set kept
    // A full-body value whose display template is not registered in the
    // current level falls back to first_person for the remote player.
    std::string remoteAppearance     = "auto";
    // Folder with the prepared level packages (game/level_package.h): "" = <game>\aimp-packages, "off" = never.
    std::string levelPackages;
    // How the other player's native copy sounds on this PC (game/full_player_audio.h).
    //   positional - default: Character_Type PLAYER2 on the copy's sound objects
    //                (the engine's own value for a player it does not own: 3D,
    //                NPC-style footsteps), player-only 2D/global events posted on
    //                its objects or by its private hiding graphs are dropped
    //   native     - leave the copy's sound exactly as the engine builds it
    std::string remoteSound          = "positional";
    // With positional: step sounds stay loaded for both players, and the partner's ladder, landing and clothes sounds come from its body (game/copy_steps.h).
    bool        remoteSteps          = true;      // [spawn] remote_steps
    // The other player's flashlight on its copy (game/full_player_torch.h): a private
    // spot light (Required_Assets/Helmets/Alien_Lights) placed every frame pass at the
    // copy's eye along the replicated aim while the partner's torch is on, parked
    // below the level otherwise. 0 leaves the copy dark. The torch level itself always
    // travels in the PLR State (byte 125).
    bool        remoteTorch          = true;      // [spawn] remote_torch
    bool        remoteSuit           = true;      // [spawn] remote_suit: Taylor wears the space suit when the player does (game/full_player_appearance.h FullPlayerSuited)
    // The other player's scripted protection on its copy (game/full_player_protection.h):
    // while the partner's own script makes it invincible or ungrabbable (a keyboard scene's
    // PlayerSceneSettings), its copy here is too, so this PC's NPCs and Alien cannot hurt
    // or grab it then. 0 is retail: only the local player is ever protected. The bits
    // themselves always travel in the PLR State (byte 126).
    bool        remoteProtection     = true;      // [spawn] remote_protection (live: keyboard_scene_client/_host passed)
    // Replay the other player's authored animations on its copy: ladder rungs, mantles and floor-vent
    // drops on its copy (game/full_player_traversal.h). The cue itself always travels
    // in the PLR State (bytes 196..251).
    bool        remoteTraversal      = true;      // [spawn] remote_traversal
    // Those animations stand where their owner's stand (levers, save terminals: game/world_animation.h Follow).
    bool        remoteAnimationTime  = true;      // [spawn] remote_animation_time
    // ... and the device's tool in the copy's hand (keycard, hacking device, cutting torch, brace: world_animation.h PropDevice).
    bool        remoteProps          = true;      // [spawn] remote_props
    // The copy has in its hand what its owner has (game/copy_hand.h): the jack's own clock, the tracker's button after a correction, the
    // device's tool gone when its owner draws, a wrong hand put right after 0.3 s. 0: as in 0.10.22.
    bool        remoteHand           = true;      // [spawn] remote_hand
    // ... and the device's own moving parts: jack, levers, crank, fuse box (device_stages.h).
    bool        remoteStages         = true;      // [spawn] remote_stages
    // The screens of the partner's devices show what they see: hacking device, terminal, keypad (game/device_screens.h, DSC1). Both players need it on.
    bool        remoteDeviceScreens  = false;     // [spawn] remote_device_screens
    // Two of them on their own: what the partner types on a keypad, and the map on the right glass of a Rewire box. 0: neither told nor shown.
    bool        remoteKeypadScreen   = true;      // [spawn] remote_keypad_screen
    bool        remoteRewireMap      = true;      // [spawn] remote_rewire_map
    bool        remoteLockers        = true;      // [spawn] remote_lockers: the partner's cupboard as seen here (game/locker_presentation.h)
    // Its sound: authored (the game's own, within locker_sound_m metres), strongbox or latch (positioned stand-ins).
    std::string lockerSound          = "authored"; // [spawn] locker_sound
    float       lockerSoundM         = 5.0f;      // [spawn] locker_sound_m
    // Keep the arms of the other player's full body at its shoulders (game/copy_pose.h Pin).
    bool        remoteCrouchShape    = true;      // [spawn] remote_crouch_shape: the partner's crouched body fits through where its owner does (src/game/copy_shape.h)
    bool        remoteDuck           = true;      // [spawn] remote_duck: the partner ducks under low tables with its owner (src/game/copy_duck.h)
    // The partner's whole body at devices, in vents and at cupboards, from the game's own clips (src/game/copy_body.h).
    unsigned    remoteDeviceBody     = 69;        // [spawn] remote_device_body: body_parts.h, terminals, vents and ventout
    // It walks and runs with the whole body, from the game's own clips, drawn only (src/game/copy_gait.h).
    bool        remoteGait           = false;     // [spawn] remote_gait
    bool        remoteDeviceFeet = true;   // [spawn] remote_device_feet: at a device whose animation pushes the body the partner steps there with its feet on the floor (copy_body.h Follower, Stepper)
    // Life in the partner's ordinary body, drawn only (src/game/copy_life.h): the sum of 1 sway, 2 steps on the spot, 4 held feet, 8 rise, 16 lean, 32 crouched too.
    unsigned    remoteDeviceSteps    = 23;            // [spawn] remote_device_steps: at levers, cranks, boxes and buttons the partner steps up, bends its knees, uses its free arm (src/game/copy_work.h)
    int         remoteLife           = 0;         // [spawn] remote_life (0..63)
    bool        remoteSmooth         = true;      // [spawn] remote_smooth: a correction of the partner is drawn as a short glide
    // The partner on this player's motion tracker (src/game/tracker_partner.h): mark, quiet, show or hide; what mark draws: ring or blip.
    std::string trackerPartner       = "mark";    // [spawn] tracker_partner
    std::string trackerPartnerLook   = "ring";    // [spawn] tracker_partner_look
    std::string trackerPartnerColor  = "FF3000";  // [spawn] tracker_partner_color: RRGGBB; amber behind the glass
    bool        remoteArmPin         = true;      // [spawn] remote_arm_pin
    bool        remoteClean          = true;      // [spawn] remote_clean: the partner without the wounds its model carries for the story (src/game/copy_wound.h)
    bool        steadyRagdolls       = true;      // [spawn] steady_ragdolls: src/game/ragdoll_pose.h
    bool        remoteItemFollow     = true;      // [spawn] remote_item_follow: held items of the partner and of replicas (src/game/npc_pose_native.cpp kItemCaller)
    bool        remoteAimFollow      = true;      // [spawn] remote_aim_follow: the partner's gun points where its owner aims (src/game/copy_aim.h)
    bool        remoteItemLook       = true;      // [spawn] remote_item_look: the partner's items are drawn as things of the world (src/game/copy_item_look.h)
    bool        remoteStoryItems     = true;      // [spawn] remote_story_items: the partner's detonator and radio scanner on LV-426 (src/game/story_item.h)
    // Host only, off by default: spawn the authored M07 Xenomorph (the same
    // CATHODE spawn flag its mission script fires; the twin `alien-spawn`
    // command) through the generic host-driven spawn, alien_delay_s after the
    // NPC channel bound the client in this load. The client's replica is
    // created by its own entity of that pair.
    bool        alienEverywhere      = false;      // [spawn] alien_everywhere (host): second_alien_policy.h kEverywhere
    int         coopDifficulty       = 0;          // [spawn] coop_difficulty 0..3 (host): game/coop_difficulty_policy.h
    bool        secondAlien          = false;      // [spawn] second_alien (host): game/second_alien_hunt.h
    bool        spawnAlien           = false;      // [spawn] alien
    int         spawnAlienDelayS     = 30;         // [spawn] alien_delay_s (0..600)
    // [spawn] alien_entry: where that Xenomorph's own create request places it. "reception" (default):
    // TECH_COMMS's own front-stage Alien entry near the CHSV01 arrival, the authored transform of M30's
    // Xenomorph_NPC_3 (authored_alien_policy.h ReceptionEntry): it hunts and kills both players. "origin":
    // its authored position, the world origin, which at CHSV01 never reaches the players (no route, no
    // line of sight; the twin scenarios that need a harmless Alien pin it). Applied by each endpoint to its
    // own host-driven spawn of that pair; both endpoints must agree.
    std::string spawnAlienEntry      = "reception";
    // [spawn] alien_clear_m (host, timed spawn only): the spawn waits until every player, the host's own
    // and the client's copy, is at least this far from the entry point (0 off, 0..50).
    float       spawnAlienClearM     = 10.0f;

    // Full-player clone ownership (see src/game/full_player_ownership.h).
    //   local  - leave the engine-computed "locally owned" byte alone (previous behaviour)
    //   window - owned only while the clone's own simulation runs
    //   remote - never owned here (measurement only; no input is applied)
    std::string ownershipMode        = "local";
    bool        ownershipOwnDamage   = true;   // window mode: apply generic hits to the clone here
    bool        ownershipYawGate     = true;   // replace the local-camera yaw slaving for the clone
    bool        ownershipAlienWindow = true;   // open the clone's window in a local Alien's updates while it engages the clone
    bool        ownershipGunfireWindow = true; // open the clone's window in the B25/B26 receivers for shots by an NPC simulated here
    // [ownership] copy_shot_lookup: a shot finds the partner's copy where its script pair resolves to nobody (most levels), so a bullet
    // costs the friend what it costs the host. 0 = the copy is a lifeless thing for it: 3 health a bullet (src/game/copy_shot.h).
    bool        ownershipCopyShotLookup = true;
    // [ownership] copy_bonus: the partner's blows and bullets have the player's difficulty bonus against NPCs (390EB0). 0 = they have none.
    bool        ownershipCopyBonus = true;
    // [ownership] copy_self_hits (host): the copy is hurt by its own blasts, by blasts without a known thrower and by script damage.
    bool        ownershipCopySelfHits = true;
    // [net] hit_feedback: a shot or blast that struck the friend on the host is shown on the friend's own player (reaction, no health).
    bool        hitFeedback = true;
    // [net] script_damage: damage a script does to the friend on its own PC (steam, fire, electricity) is asked of the host, which
    // owns the friend's health. 0 = it is lost.
    bool        scriptDamage = true;
    // [net] friend_blast_hits (host): an NPC that the friend's own molotov or bomb struck on the friend's screen is struck here too, once
    // (net/native_event_policy.h BlastHit). 0 = only what the copy's throw, 100 to 200 ms later, reaches here.
    bool        friendBlastHits = true;
    // [net] friend_hits (both): what the friend's own shots strike on its screen is what they strike (net/native_event_policy.h FriendHit), blows at people
    // too. 0 on either side = the host's copy of the friend decides, as until 0.10.33.
    bool        friendHits = true;
    // [net] friend_throws (each game for the partner's copy in it): the copy throws what its owner's game threw, from there and as fast, and that
    // goes off and draws NPCs where its owner saw it (game/own_acts.h). 0 = the copy throws by its own hand, as until 0.10.35.
    bool        friendThrows = true;
    // [net] friend_shot_noise (host): the friend's shot is heard by the NPCs also when its copy did not fire. 0 = only the copy's own shots.
    bool        friendShotNoise = true;
    // [net] friend_hidden_bit (each game for the partner's copy in it): hidden on its owner's screen is hidden here, also while the hiding channel is
    // down (game/copy_hidden.h). 0 = only what that channel says.
    bool        friendHiddenBit = true;
    // [net] friend_blows (both; needs friend_hits): the friend's blows count at Working Joes too as it sees them land: it tells the start of a swing and the
    // impact, the host's Joe says by its own rule whether it catches the swing (net/native_event_policy.h SwingLedger). 0 on either side = as in 0.10.35:
    // the host's copy of the friend strikes the Joes.
    bool        friendBlows = true;
    // [ownership] npc_sense_copy (host): the host's NPCs (Joes, androids, humans, the Alien) notice the
    // client's copy through the local-player-only sense paths too: the local-player sight query 31F3F0
    // for every NPC kind, flashlight sighting (331BE0 per record, the director's 31B140 pass) and the
    // human "player aims at me" read 385BF0 (src/game/alien_perception.cpp, "NPC senses of the copy").
    bool        ownershipNpcSenseCopy = true;
    // [ownership] npc_sight_owner (host): the points an NPC casts its sight rays at on the partner's copy are made from its
    // owner's own eye, as the partner's own game makes them, not from the copy's full body (src/game/copy_sight.h).
    bool        ownershipNpcSightOwner = true;
    // [ownership] npc_cone_copy (host): script view cones that watch "the player" (TriggerViewCone with a
    // VariableThePlayer target: the CCTV_Camera archetype) test the client's copy too, so a security camera
    // that spots the friend raises the same alarm (Androids AGGRESSIVE) it raises for the host's player
    // (src/game/alien_perception.cpp "View cones").
    bool        ownershipNpcConeCopy = true;
    // [ownership] npc_notice_copy: the director's "first Joe to notice the player" (30E700: an idle/alert
    // Android within 5 m whose record of the player passed its threshold, facing the player who faces it,
    // looks at the player's camera and says bark 0x1C) for the friend too. Host: the pass runs a second time
    // for the client's copy with its own state, the look is not shown on the host's Joe, and the begin/end
    // travels on NVC1 (version 2). Client: its own pass starts no notice of a replica; the host's begins
    // start the same look on the replica at the client's own camera (src/game/npc_notice.cpp).
    bool        ownershipNpcNoticeCopy = false;   // default 1 once joe_notice_stinger_client passes live
    // [ownership] story_gate_copy (host): M07 story gates that read VariableThePlayer answer the player
    // nearer to their NPC (src/game/story_gates.cpp, generated story_gate_catalog.h): the front-desk and
    // corridor conversations' 3 m distance checks, Convo membership (FrontDesk, FrontDesk_1) and the corridor
    // Joe's CMD_Idle facing. Their start volumes (trigger class SE) then pass for the copy too and are relayed;
    // the client replays them with its own player. Off: retail (host's player only; SE behaves as SP).
    bool        ownershipStoryGateCopy = false;   // default 1 once story_desk_client passes live
    // [ownership] npc_chatter_copy (host): squad idle chatter 2DF340 picks its speaker nearest "the player"
    // (33B200) and a kind-6 speaker near it says 0x1C; both 38BAF0 reads answer the player nearer to the squad
    // (src/game/npc_chatter.cpp). The line reaches the client through the NVC1 bark relay.
    bool        ownershipNpcChatterCopy = false;  // default 1 once a live census shows copy-chosen lines
    // [ownership] nearer_sight / nearer_prey / nearer_idle (host): three inline players[0] reads answer the
    // nearer of the host's player and the client's copy (src/game/nearer_player.h):
    // - nearer_sight: the visibility manager's ray priority (325330: pool 1 within 20 m of the player,
    //   served before pool 0 by the per-frame ray scheduler 3F3440), so sight rays around the friend are
    //   not queued behind the host's.
    // - nearer_prey: 2D7040's 10 m rule that keeps an NPC target with stale senses relevant (an Alien or
    //   human hunting an NPC near the friend keeps it).
    // - nearer_idle: an NPC without a selected target looks at / reacts to the nearer player (00C1C0).
    bool        ownershipNearerSight = true;   // live: joe_notice_far_client/joe_cctv_far passed
    bool        ownershipNearerPrey = true;    // same
    bool        ownershipNearerIdle = true;    // same
    // [ownership] activity_copy (host): the client's copy is a second activity centre of the level. CATHODE's
    // ZoneManager keeps live (loaded, not suspended) only the zone holding the local camera and its neighbours;
    // with this on, the copy's zone counts as one too, so NPCs, view cones, triggers and doors near the friend
    // keep running on the host when the host is far away (src/game/world_activity.cpp).
    bool        ownershipActivityCopy = true;
    bool ownershipCopyWeaponGate = true;        // [ownership] copy_weapon_gate: the partner's swings and grabs leave this player's hands alone (game/copy_weapon_gate.h)
    bool ownershipSwingAtHolder = true;         // [ownership] swing_at_holder: a player can strike the Joe that holds its partner (game/holder_swing.h)
    bool ownershipShotFreesPartner = true;      // [ownership] shot_frees_partner (host): a gunshot of the free player at the Joe that holds the other one makes it let go (game/holder_swing.h)
    bool ownershipOwnEffects = true;            // [ownership] own_effects: the partner's falls, blows and shots move neither this view nor this pad (game/own_effects.h)
    bool ownershipCopyCameraNames = true;       // [ownership] copy_camera_names: cameras of the copy's private graphs are cameras of their own (game/copy_camera_gate.h)
    bool ownershipCopyCameraWatch = true;       // [ownership] copy_camera_watch: a view that hangs on the partner's body for a second is given back
    bool ownershipVentPassage = true;           // [ownership] vent_passage: a wall vent's barrier for players lets the partner's copy out (game/vent_passage.h)
    bool ownershipOwnLookWatch = true;          // [ownership] own_look_watch: look limits of a device or vent that outlive its animation are lifted (game/own_view.h)
    bool ownershipScriptLockGuard = false;      // [ownership] script_lock_guard: a caught fault leaves the engine's script lock held; given back at the frame (game/script_lock_guard.h)
    bool ownershipCopyCameraGate = true;        // [ownership] copy_camera_gate: the partner's actions never take this machine's view (game/copy_camera_gate.h)
    // [ownership] tension_mirror (client): the friend's tension music follows the host's NPCs. The music
    // update 2BCEA0 reads which NPC hunts the local player (0A3D0) and how aware the director's agents are
    // of it (2E0460); held replicas run neither, so the host sends who its NPCs hunt and its awareness of
    // the copy (NTS1) and the client answers those two reads with them (src/game/npc_tension.cpp).
    bool        ownershipTensionMirror = true;
    bool        ownershipBurningWatch = true;    // [ownership] burning_watch: a player that burns although it stands in no fire is put out (game/burning.h)
    bool        ownershipNpcEyes = true;     // [ownership] npc_eyes (client): a Joe that is aggressive on the host has red eyes here too (game/npc_eyes.h)
    // [ownership] tension_alien_mirror (client): the Alien branch of the same music update. 2BCEA0's state 1
    // (nearest Alien, not hidden) plays the Alien's awareness of its own selected record (0128E0 at 2BD3DD,
    // 2D5270 at 2BD3FA); a held replica has no live selection. With this on, the host's Alien awareness of
    // the friend (NTS1 v2) answers those two reads. Default 0 until tension_alien_client passes live.
    bool        ownershipTensionAlienMirror = false;
    // [ownership] awareness_monitor_mirror (client): NPC_Highest_Awareness_Monitor (12 in TECH_COMMS: M07,
    // Audio_AI_Monitor) and the squad awareness monitors read each NPC's director entry (+30 target via
    // 2D46B0, +58 state via 2D47B0, +5C peak via 2D4730); a held replica's entry never changes. With this on,
    // those reads answer the host's entry for the replica and the client latches the director's re-evaluation
    // (31AFE0, message 6) when the host's view changes. Default 0 until awareness_monitor_client passes live.
    bool        ownershipAwarenessMonitorMirror = true;  // live: awareness_monitor_client passed
    bool        weaponRelay          = true;   // [npc] weapon_relay: host NPC shots and draw state presented on the client's replicas
    // [npc] attack_pacing_copy (host): the client's copy gets its own NPC attack pacing, as retail gives
    // the local player: the director's 1.1 s attack window between attacks, the per-frame attack token
    // and its own grapple clock (src/game/npc_attack_pacing.h). 0 = retail (the copy's attacks are
    // unpaced, a hit on either player holds grapples on both): the measurement baseline.
    bool        npcAttackPacingCopy  = true;
    // [npc] floor_joe_grabs, heavy_joe_grabs (host): the grab of a Joe that lies on the floor, and those of the heavy Joes, are shown on both PCs. 0: they
    // are not sent, and one that takes the friend is let go at once.
    bool        npcFloorJoeGrabs     = true;
    bool        npcShowFinishingMove = true;   // [npc] show_finishing_move (host): the friend sees a Joe finish the host (game/npc_paired_descriptor.h Finishes; finisher_shown_host)
    bool        npcKillToTheEnd = true;   // [npc] kill_to_the_end (both): a player the Alien kills stays in the kill's last pose on its partner's screen until its own game is done with it (game/alien_kill.h)
    bool        npcGrabWindow = true;     // [npc] grab_window (both): the prompt of a grab opens with the host's strangling at the latest (net/npc_paired_window.h)
    bool        npcHeavyJoeGrabs     = true;
    bool        npcDeathFall         = true;      // [net] npc_death_fall (client): an NPC that the host says is dead falls at once (game/npc_death_fall.h)
    bool        npcKillPicture       = true;      // [net] npc_kill_picture (host): the Alien's kill of a person or a Joe is shown to the friend (net/npc_kill_picture.h)
    int         npcPoseHoldMs        = 1000;      // [net] npc_pose_hold_ms (client): so long an NPC keeps its last picture when the host's next one is late (game/npc_pose_native.cpp)
    bool        alienWalkOn          = true;      // [net] alien_walk_on (client): the followed Alien walks on instead of stopping and starting twice a second, which doubled its steps; 0: as until 0.10.36 (game/npc_walk_ahead.h)
    float       npcRunSpeed          = 8.0f;      // [net] npc_run_speed (client): m/s a person or a Joe is followed with; 3: as until 0.10.27 (game/npc_kind.h)
    // [npc] paired_begin_journal (host): a generic NPC grab whose Begin no capture sent before its End is sent
    // as that Begin, then the End (the friend sees a grab shorter than one paired send), and an End-only
    // state the peer must refuse goes out once, not ~8x/s (net/npc_paired_journal.h). Ordinary v1 State
    // packets: an older peer consumes them as an in-time Begin. 0 = the old latest-state-only sends.
    bool        npcPairedBeginJournal = true;

    // Alien pacing with two players (host only; src/game/alien_perception.cpp
    // Director*). director_focus = target: the STALK sweep and objective, the
    // job activity and the HIDING_PLAYER end-of-search hint follow a local
    // Alien's own selected target when that is the remote player's copy, as
    // they follow the local player in retail; host = retail (local player only).
    // director_exposure = 1: the copy facing the Alien up close fills its menace
    // gauge like the local camera does (2FBEB0/2F4720), so it backs off for the
    // friend too. hiding_search_flare = 1: the copy's private Hiding_logic runs
    // the occupied cupboard's authored search flare (SearchFlareHidingSpotCombi_1),
    // as a local hide does (player_hiding_kill_native.cpp LinkTarget).
    // director_exposure_probe = 1 (both sides): the client runs the retail menace
    // exposure leaves (2CEC00 range, 2CEC70 frustum, 2CF080/2CEFA0 rays) against
    // its own camera on its replica of the Alien and sends DXP1
    // (net/director_exposure_wire.h); the host then fills the gauge from that
    // report instead of the copy's aim-cone approximation (game/director_exposure.cpp).
    // A host without a live report (an older client, probe off) keeps the approximation.
    std::string directorFocus        = "target";
    bool        directorTurns        = true;   // while it hunts nobody: alien_hint_turn.h; 0 = the host, as before 0.10.38
    bool        directorExposure     = true;
    bool        directorExposureProbe = false;
    bool        hidingSearchFlare    = true;

    std::string path;
};

} // namespace aimp
