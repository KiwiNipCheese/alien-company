cmake_minimum_required(VERSION 3.20)
project(AlienIsolationMP CXX C)

# ---------------------------------------------------------------------------
# AI.exe is a 32-bit PE32 image (verified via tools/recon.py). Everything we
# build has to be x86 or it will not load into the process at all.
# ---------------------------------------------------------------------------
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "Must configure for x86/Win32 -- AI.exe is 32-bit. "
                        "Use tools/dev.ps1 build, which sets up the vcvars32 environment.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Static CRT: the mod DLL must not depend on a VC++ redistributable being
# installed, because it is loaded into someone else's game process.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Retained source evidence uses the same bounded wire decoders as the native
# receiver. This executable never opens a process or loads the mod DLL.
add_executable(analyze_alien_recording tools/analyze_alien_recording.cpp)
target_include_directories(analyze_alien_recording PRIVATE src)
target_compile_definitions(analyze_alien_recording PRIVATE NOMINMAX)
target_compile_options(analyze_alien_recording PRIVATE /EHsc)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# --- MinHook (C, x86 trampoline hooking) -----------------------------------
add_library(minhook STATIC
    vendor/minhook/src/buffer.c
    vendor/minhook/src/hook.c
    vendor/minhook/src/trampoline.c
    vendor/minhook/src/hde/hde32.c
    vendor/minhook/src/hde/hde64.c
)
target_include_directories(minhook PUBLIC vendor/minhook/include)
set_property(TARGET minhook PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# ---------------------------------------------------------------------------
# The mod ships as a transparent proxy for one of the DLLs AI.exe imports.
#
# xinput1_3 was chosen after two other candidates were ruled out by experiment:
#
#   winmm  - Steam injects gameoverlayrenderer.dll at process creation, and it
#            statically imports WINMM and PSAPI. Those are therefore already
#            loaded from System32 before AI.exe's own imports are bound, so a
#            copy in the game folder is never consulted. Verified with
#            tools/lsmod32.exe: the process had SysWOW64\WINMM.dll loaded.
#
#   dxgi   - Windows applies a DXGI compatibility shim to this game. AcGenral's
#            NS_DXGICompat::EnableDXGICompat calls a dxgi export from the loader's
#            post-snap notification, which runs BEFORE any DllMain. Our forwarding
#            table was still zeroed, so the game died with an access violation at
#            address 0 during process init. Captured under cdb.
#
# xinput1_3 has no compat shim (AcGenral only ships NS_DXGICompat, NS_D3D12Compat
# and NS_DX9on12Compat), is not imported by the Steam overlay, is not a KnownDLL,
# and leaves d3d11.dll free for Alias Isolation so both mods can coexist.
#
# Regenerate the stubs with:
#   python tools/gen_proxy.py C:\Windows\SysWOW64\XINPUT1_3.dll src/loader
# ---------------------------------------------------------------------------
set(AIMP_PROXY_DLL "xinput1_3" CACHE STRING "System DLL to impersonate")

add_library(aimp SHARED
    src/game/character_assets.cpp
    src/game/level_overlay.cpp
    src/game/level_package.cpp
    src/game/npc_hearing.cpp
    src/game/own_acts.cpp
    src/game/copy_hidden.cpp
    src/game/copy_wound.cpp
    src/game/alien_hiding_probe.cpp
    src/game/npc_voice.cpp
    src/game/npc_tension.cpp
    src/game/npc_eyes.cpp
    src/game/npc_notice.cpp
    src/game/npc_chatter.cpp
    src/game/story_gates.cpp
    src/game/copy_camera_gate.cpp
    src/game/copy_weapon_gate.cpp
    src/game/holder_swing.cpp
    src/game/tracker_partner.cpp
    src/net/ping.cpp
    src/game/player_keys.cpp
    src/game/copy_shape.cpp
    src/game/copy_shot.cpp
    src/game/own_effects.cpp
    src/game/view_trace.cpp
    src/game/engine_clock.cpp
    src/game/ragdoll_pose.cpp
    src/game/ui_thread.cpp
    src/game/grab_partner.cpp
    src/game/file_reader_note.cpp
    src/game/nearer_player.cpp
    src/game/npc_native_action.cpp
    src/game/story_triggers.cpp
    src/game/level_scripts.cpp
    src/game/lift_rides.cpp
    src/game/scene_relay.cpp
    src/game/beat_relay.cpp
    src/game/npc_held.cpp
    src/game/together.cpp
    src/game/movie_relay.cpp
    src/game/rewire_relay.cpp
    src/game/container_doors.cpp
    src/game/ending.cpp
    src/game/own_death.cpp
    src/game/device_screens.cpp
    src/game/container_doors.cpp
    src/game/vent_ambush.cpp
    src/game/device_in_use.cpp
    src/game/prompt_mark.cpp
    src/game/give_item.cpp
    src/game/shared_recordings.cpp
    src/game/spectate.cpp
    src/game/stand_inside.cpp
    src/game/after_kill.cpp
    src/game/burning.cpp
    src/game/restore_wait.cpp
    src/game/spawn_guard.cpp
    src/game/crowd_test.cpp
    src/game/objective_mirror.cpp
    src/game/world_activity.cpp
    src/game/remote_equipment.cpp
    src/game/full_player_copy.cpp
    src/game/full_player_audio.cpp
    src/game/copy_steps.cpp
    src/game/alien_steps.cpp
    src/game/full_player_torch.cpp
    src/game/copy_visor.cpp
    src/game/own_equipment.cpp
    src/game/copy_item_look.cpp
    src/game/full_player_protection.cpp
    src/game/full_player_traversal.cpp
    src/game/player_swap.cpp
    src/game/own_load.cpp
    src/game/own_profile.cpp
    src/game/second_alien.cpp
    src/game/coop_difficulty.cpp
    src/game/loading_screen.cpp
    src/game/level_warm.cpp
    src/game/full_player_retirement.cpp
    src/game/full_player_death_retirement.cpp
    src/game/full_player_catalog_lifetime.cpp
    src/game/full_player_aim.cpp
    src/game/full_player_equipment.cpp
    src/game/story_item.cpp
    src/game/full_player_held.cpp
    src/game/full_player_thrown.cpp
    src/game/full_player_heal.cpp
    src/game/full_player_explosion.cpp
    src/game/player_hiding_native.cpp
    src/game/player_hiding_kill_native.cpp
    src/game/private_hiding_graph.cpp
    src/game/full_player_identity.cpp
    src/game/fresh_checkpoint.cpp
    src/game/join_arrival.cpp
    src/game/rejoin_inventory.cpp
    src/game/friend_saves.cpp
    src/game/full_player_paired.cpp
    src/game/full_player_damage.cpp
    src/game/full_player_death.cpp
    src/game/full_player_ownership.cpp
    src/game/npc_ownership.cpp
    src/game/npc_death_fall.cpp
    src/game/read_watch.cpp
    src/game/authored_alien.cpp
    src/game/alien_replica_owner.cpp
    src/game/alien_lifecycle_native.cpp
    src/game/alien_replica_native.cpp
    src/game/alien_paired_native.cpp
    src/game/alien_traversal_native.cpp
    src/game/alien_relocation_native.cpp
    src/game/alien_activity_descriptor.cpp
    src/game/alien_perception.cpp
    src/game/director_exposure.cpp
    src/game/alert_trace.cpp
    src/game/suspicious_items.cpp
    src/game/pickup_native.cpp
    src/game/loot_seed.cpp
    src/game/tool_native.cpp
    src/game/access_native.cpp
    src/game/twin_items.cpp
    src/loader/dllmain.cpp
    src/loader/${AIMP_PROXY_DLL}_stubs.cpp
    src/core/log.cpp
    src/core/crash_record.cpp
    src/core/file_digest.cpp
    src/core/hooks.cpp
    src/core/config.cpp
    src/core/console.cpp
    src/core/hotkeys.cpp
    src/game/d3d11_hooks.cpp
    src/game/intro_skip.cpp
    src/game/bone_scan.cpp
    src/game/depth_capture.cpp
    src/game/depth_probe.cpp
    src/game/entity_probe.cpp
    src/game/character_spawn_trace.cpp
    src/game/character_spawn.cpp
    src/game/script_lock_guard.cpp
    src/game/load_watch.cpp
    src/game/agent_control.cpp
    src/game/npc_live.cpp
    src/game/npc_target.cpp
    src/game/player_teleport.cpp
    src/game/gamepad_demo.cpp
    src/game/checkpoint_control.cpp
    src/game/door_trace.cpp
    src/game/clone_runtime.cpp
    src/game/clone_animation.cpp
    src/game/clone_physics.cpp src/game/copy_drive.cpp
    src/game/clone_walk.cpp
    src/game/clone_stance.cpp
    src/game/clone_pose.cpp src/game/copy_pose.cpp src/game/copy_smooth.cpp src/game/copy_sight.cpp src/game/copy_duck.cpp src/game/body_clips.cpp src/game/move_trace.cpp
    src/game/npc_pose_native.cpp
    src/game/npc_paired_native.cpp
    src/game/npc_copy_kill.cpp
    src/game/npc_attack_pacing.cpp
    src/game/fair_grab.cpp
    src/game/native_health_sync.cpp
    src/game/clone_sight.cpp
    src/game/clone_struggle.cpp
    src/game/clone_player_attack.cpp
    src/game/gbuffer_dump.cpp
    src/game/write_watch.cpp
    src/game/occlusion_report.cpp
    src/game/save_probe.cpp
    src/game/skin_probe.cpp
    src/game/game_state.cpp
    src/net/transport.cpp
    src/net/udp_link.cpp
    src/core/twin.cpp
    src/core/audio_tap.cpp
    src/game/native_net_capture.cpp
    src/game/native_event_relay.cpp
    src/game/npc_weapon_relay.cpp
    src/net/native_event_channel.cpp
    src/core/relaunch.cpp
    src/game/save_guard.cpp
    src/game/stats_guard.cpp
    src/game/debug_checkpoint.cpp
    src/game/session_guards.cpp
    src/game/partner_leftovers.cpp
    src/net/alive_beat.cpp
    src/net/share_engine.cpp
    src/net/share_channel.cpp
    src/net/avatar_channel.cpp
    src/net/player_channel.cpp
    src/net/pickup_channel.cpp
    src/net/tool_channel.cpp
    src/net/access_channel.cpp
    src/net/alien_channel.cpp
    src/net/feature_recovery.cpp
    src/net/hiding_channel.cpp
    src/net/hiding_kill_channel.cpp
    src/net/multiplayer_replay.cpp
    src/net/world_channel_replay.cpp
    src/net/load_channel.cpp
    src/net/level_transition_native.cpp
    src/game/checkpoint_identity.cpp
    src/net/door_channel.cpp
    src/net/npc_position_channel.cpp
    src/game/npc_position_native.cpp
    src/game/npc_lifecycle_native.cpp
    src/game/tech_comms_scope.cpp
    src/game/level_registry.cpp
    src/game/npc_replica_native.cpp
    src/game/npc_replica_ai.cpp
    src/net/session.cpp
    src/net/pause_channel.cpp
    src/game/pause_native.cpp
    src/game/running_screens.cpp
    src/net/load_wait.cpp
    src/net/arrival_cover.cpp
    src/game/level_state_native.cpp
    src/core/session_clock.cpp
    src/core/window_watch.cpp
    src/net/steam_lobby.cpp
    src/render/debug_renderer.cpp
    src/render/hud_notice.cpp
    src/render/dark_frame.cpp
    src/render/mesh.cpp
)

set_target_properties(aimp PROPERTIES
    OUTPUT_NAME "${AIMP_PROXY_DLL}"
    PREFIX ""
    LINK_FLAGS "/DEF:${CMAKE_CURRENT_SOURCE_DIR}/src/loader/${AIMP_PROXY_DLL}_exports.def"
)

# Debuggers/overlays may retain the running build's PDB. Give the next link its
# own symbols file instead of making an edit/build wait for that handle to close.
string(TIMESTAMP AIMP_SYMBOL_STAMP "%Y%m%dT%H%M%SZ" UTC)
set_target_properties(aimp PROPERTIES PDB_NAME "xinput1_3-${AIMP_SYMBOL_STAMP}"
    PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/symbols")

target_include_directories(aimp PRIVATE src vendor/glm)
# Only MinHook is linked. d3dcompiler is resolved at runtime, and d3d11/dxgi
# are used purely through COM vtables and __uuidof, so neither contributes an
# import. That matters: this DLL *is* dxgi.dll as far as the game is concerned,
# and a load-time self-import would be a circular dependency.
# ws2_32 backs [net] transport = udp (src/net/udp_link.cpp); AI.exe already
# imports WS2_32.dll, so it adds no new module to the process.
# ole32 backs the twin testbed's per-process audio mute (src/core/twin.cpp);
# AI.exe already imports ole32.dll.
# gdi32 draws the on-screen notice into memory (src/render/hud_notice.cpp); user32 already loads it.
target_link_libraries(aimp PRIVATE minhook ws2_32 ole32 gdi32)
target_compile_definitions(aimp PRIVATE
    WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS
    GLM_FORCE_CTOR_INIT
)
target_compile_options(aimp PRIVATE /W3 /GR- /EHsc /Zi)
# Keep optimized code and a matching PDB for startup thread-stack captures.
target_link_options(aimp PRIVATE /DEBUG:FULL /OPT:REF /OPT:ICF)
