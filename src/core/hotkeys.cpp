#include "core/hotkeys.h"

#include "core/config.h"
#include "core/log.h"
#include "game/bone_scan.h"
#include "game/d3d11_hooks.h"
#include "game/depth_probe.h"
#include "game/entity_probe.h"
#include "game/character_spawn_trace.h"
#include "game/character_spawn.h"
#include "game/clone_walk.h"
#include "game/gamepad_demo.h"
#include "game/clone_pose.h"
#include "game/clone_sight.h"
#include "game/game_state.h"
#include "game/gbuffer_dump.h"
#include "game/occlusion_report.h"
#include "game/save_probe.h"
#include "game/skin_probe.h"

#include <windows.h>

namespace aimp {
namespace {

bool down[256] = {};
bool hadGameFocus = false;

bool UpdateFocus()
{
    DWORD foregroundPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foregroundPid);
    const bool focused = foregroundPid == GetCurrentProcessId();
    // Synchronize on either side of a focus transition: keys held while
    // returning to the game must be released before they can trigger a probe.
    if (!focused || !hadGameFocus) {
        for (int key = 0; key < 256; ++key)
            down[key] = (GetAsyncKeyState(key) & 0x8000) != 0;
        hadGameFocus = focused;
        return false;
    }
    return true;
}

// Edge-triggered: a key must be released before it fires again, otherwise a
// single press toggles dozens of times at frame rate.
bool Pressed(int vk)
{
    if (vk < 0 || vk > 255) return false;

    const bool nowDown = (GetAsyncKeyState(vk) & 0x8000) != 0;
    const bool fired = nowDown && !down[vk];
    down[vk] = nowDown;
    return fired;
}

} // namespace

const char* DepthModeName()
{
    const Config& cfg = Config::Get();
    if (!cfg.sceneRender) return "present-time (no depth possible)";
    if (!cfg.occlude)     return "scene pass, depth off";
    return cfg.depthFunc == "greater" ? "scene pass, greater (reversed-Z)"
                                      : "scene pass, less (standard)";
}

void PollDebugHotkeys()
{
    ClonePosePoll();
    CloneSightPoll();
    // Development keys sit on F1-F12, L, B, K, digits and punctuation: one F10 by accident would end the session.
    if (!UpdateFocus() || !Config::Get().debugHotkeys) {CloneDriveInput(0,0,false);return;}
    Config& cfg = Config::Get();
    const bool driveModifiers=(GetAsyncKeyState(VK_CONTROL)&0x8000) ||
        (GetAsyncKeyState(VK_SHIFT)&0x8000) || (GetAsyncKeyState(VK_MENU)&0x8000);
    CloneDriveInput(driveModifiers?0:((GetAsyncKeyState(VK_UP)&0x8000)!=0)-((GetAsyncKeyState(VK_DOWN)&0x8000)!=0),
        driveModifiers?0:((GetAsyncKeyState(VK_RIGHT)&0x8000)!=0)-((GetAsyncKeyState(VK_LEFT)&0x8000)!=0),
        GameState::Get().CameraValid() && !(GetAsyncKeyState(VK_ESCAPE)&0x8000));
    if(Pressed('5') && (GetAsyncKeyState(VK_CONTROL)&0x8000) && (GetAsyncKeyState(VK_SHIFT)&0x8000))
        CharacterSpawnDriveToggle();
    if(Pressed('4') && (GetAsyncKeyState(VK_CONTROL)&0x8000) && (GetAsyncKeyState(VK_SHIFT)&0x8000))
        CharacterSpawnStanceToggle();
    if(Pressed('3') && (GetAsyncKeyState(VK_CONTROL)&0x8000) && (GetAsyncKeyState(VK_SHIFT)&0x8000))
        CharacterSpawnPoseToggle();
    if(Pressed('2') && (GetAsyncKeyState(VK_CONTROL)&0x8000) && (GetAsyncKeyState(VK_SHIFT)&0x8000))
        CharacterSpawnSightToggle();
    if(Pressed('1') && (GetAsyncKeyState(VK_CONTROL)&0x8000) && (GetAsyncKeyState(VK_SHIFT)&0x8000))
        CharacterSpawnPeerPoseToggle();

    if (Pressed(VK_F2))
    {
        DepthProbeRequestAll();
        AIMP_INFO("[F2] probing EVERY depth buffer bound this frame");
        D3D11LogSceneConstants();
    }

    if (Pressed(VK_F3))
    {
        // Supersedes the bare depth probe that used to live here. That probe
        // only ever said what was in the buffer, which never distinguished a
        // depth problem from our draw not happening in the scene pass at all.
        OcclusionReportRequest();
        AIMP_INFO("[F3] full occlusion report on the next frame");
        D3D11LogSceneConstants();
    }

    if (Pressed(VK_F1))
    {
        SaveProbeReport();
    }

    if (Pressed(VK_F12))
    {
        cfg.hdrEncode = !cfg.hdrEncode;
        AIMP_INFO("[F12] RGBM HDR encoding -> %s", cfg.hdrEncode ? "on" : "off");
    }

    // --- injection-point scrubber -----------------------------------------
    if (Pressed(VK_PRIOR))      // PageUp
    {
        cfg.sceneInjectIndex++;
        AIMP_INFO("[PgUp] inject at render-target change %d (of %d last frame)",
                  cfg.sceneInjectIndex, D3D11RenderTargetChangesLastFrame());
    }
    if (Pressed(VK_NEXT))       // PageDown
    {
        if (cfg.sceneInjectIndex > -1) cfg.sceneInjectIndex--;
        AIMP_INFO("[PgDn] inject at render-target change %d (of %d last frame)",
                  cfg.sceneInjectIndex, D3D11RenderTargetChangesLastFrame());
    }
    if (Pressed(VK_HOME))
    {
        cfg.sceneInjectIndex = -1;
        AIMP_INFO("[Home] injection point back to auto");
    }
    if (Pressed(VK_F4))
    {
        D3D11DumpNextFrameTargets();
        AIMP_INFO("[F4] logging every render-target change for one frame");
    }

    if (Pressed(VK_END))
    {
        GBufferDumpRequest();
        AIMP_INFO("[End] saving every G-buffer target to aimp_gbuffer*.bmp");
    }

    // Insert steps the player-entity search: first press scans, each later
    // press keeps only the values that moved the same way you did.
    if (Pressed(VK_INSERT))
    {
        EntityProbeStep();
        AIMP_INFO("[Ins] entity probe step");
    }
    if (Pressed(VK_DELETE))
    {
        EntityProbeReset();
    }

    // Backtick: list every character in the level by scanning for the class
    // vtable rather than for positions.
    if (Pressed(VK_OEM_3))
    {
        EntityListStep();
        AIMP_INFO("[`] enumerating characters");
    }

    // Backslash: walk the character pool outwards from the player's slot.
    if (Pressed(VK_OEM_5))
    {
        EntityPoolStep();
        AIMP_INFO("[backslash] walking the character pool");
    }

    // Numpad 4 (or L): watch a zeroed Character-pool slot. The next streamed
    // Character writes its vtable there and exposes the real construction path.
    if (Pressed(VK_NUMPAD4) || Pressed('L'))
    {
        EntitySpawnWatchStep();
        AIMP_INFO("[L/num4] watching the next free Character slot");
    }

    if (Pressed(VK_NUMPAD5)) CharacterSpawnTraceEnable();

    // Numpad 6: ask the engine for one more NPC in front of you, through the
    // same request path level loading uses. Numpad 7 destroys it again.
    if (Pressed(VK_NUMPAD6)) CharacterSpawnRequest();
    if (Pressed('6') && (GetAsyncKeyState(VK_CONTROL) & 0x8000)) CharacterSpawnStrugglePulse();
    if (Pressed(VK_NUMPAD7)) CharacterSpawnDespawn();
    if (Pressed('7') && (GetAsyncKeyState(VK_CONTROL) & 0x8000)) CharacterSpawnPlayerAttackToggle();
    const bool num8 = Pressed(VK_NUMPAD8), row8 = Pressed('8');
    const bool control8 = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
    if (control8 && (num8 || row8) && (GetAsyncKeyState(VK_SHIFT) & 0x8000)) CharacterSpawnWalkToggle();
    else if (control8 && (num8 || row8)) CharacterSpawnPhysicsToggle();
    else if (num8) CharacterSpawnPuppetToggle();
    const bool topRow9 = Pressed('9');
    if (Pressed(VK_NUMPAD9) || (topRow9 && (GetAsyncKeyState(VK_CONTROL) & 0x8000)))
        CharacterSpawnRequest(true, (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_SHIFT) & 0x8000));
    if (Pressed('0') && (GetAsyncKeyState(VK_CONTROL) & 0x8000))
        CharacterSpawnPeerToggle((GetAsyncKeyState(VK_SHIFT) & 0x8000)!=0);

    // Minus: the first write. Teleports the nearest NPC in front of you and
    // watches whether the value survives the next few frames.
    if (Pressed(VK_OEM_MINUS))
    {
        EntityMoveStep();
        AIMP_INFO("[-] moving the nearest NPC");
    }

    // Equals: find the instruction that writes an NPC's transform.
    if (Pressed(VK_OEM_PLUS))
    {
        EntityWatchStep();
        AIMP_INFO("[=] watching for writes to the nearest NPC's position");
    }

    // Open bracket: find the field that marks a Character as the player.
    if (Pressed(VK_OEM_4))
    {
        EntityDiffStep();
        AIMP_INFO("[[] diffing your character against the NPCs");
    }

    // Close bracket: write poke_fields onto the nearest NPC; press again to
    // undo. This is how we ask whether the game will treat a second character
    // as a player.
    if (Pressed(VK_OEM_6))
    {
        EntityPokeStep();
        AIMP_INFO("[]] poking the nearest NPC");
    }

    // Find everything holding a pointer to your character.
    //
    // Bound to Numpad 0 as well as semicolon: the OEM_* virtual keys are
    // layout-dependent (VK_OEM_1 is only ';' on a US keyboard), and a keypress
    // that silently does nothing is indistinguishable from a scan that found
    // nothing. The numpad codes are the same everywhere.
    if (Pressed(VK_OEM_1) || Pressed(VK_NUMPAD0))
    {
        EntityRefsStep();
        AIMP_INFO("[;/num0] scanning for references to your character");
    }

    // Comma: grab the nearest character and hold it in front of you, writing
    // its position every frame instead of once.
    // Period: what classes have a position near me? Includes other nearby
    // objects; captured Working Joes already use the known Character vtable.
    if (Pressed(VK_OEM_PERIOD) || Pressed(VK_NUMPAD1))
    {
        EntityNearbyStep();
        AIMP_INFO("[./num1] scanning for nearby object classes");
    }

    // Numpad 2 (or B): watch the nearest character's AI blackboard and report
    // what changes. This is how we measure perception instead of guessing at it.
    if (Pressed(VK_NUMPAD2) || Pressed('B'))
    {
        EntityBlackboardToggle();
        AIMP_INFO("[B/num2] blackboard watch toggle");
    }

    // Numpad 3 (or K): capture the vertex-stage bindings of the next frame's
    // character draws, looking for the bone matrix palette.
    if (Pressed(VK_NUMPAD3) || Pressed('K'))
    {
        SkinProbeRequest();
        AIMP_INFO("[K/num3] looking for the bone palette in the next frame");
    }

    if (Pressed(VK_OEM_COMMA))
    {
        EntityDragToggle();
        AIMP_INFO("[,] drag toggle");
    }

    if (Pressed(VK_OEM_2))      // forward slash
    {
        EntityDumpFieldsStep();
        AIMP_INFO("[/] dumping the nearest character's fields");
    }

    if (Pressed(VK_OEM_7))
    {
        cfg.showCharacters = !cfg.showCharacters;
        if (cfg.showCharacters) EntityTrackScan();
        else GameState::Get().RemoveNpcMarkers();
        AIMP_INFO("['] character markers -> %s", cfg.showCharacters ? "on" : "off");
    }

    if (Pressed(VK_F5))
    {
        cfg.scanBoneBuffers = !cfg.scanBoneBuffers;
        AIMP_INFO("[F5] bone-palette scan -> %s", cfg.scanBoneBuffers ? "ON" : "off");
        if (!cfg.scanBoneBuffers) BoneScanReport();
    }

    if (Pressed(VK_F6))
    {
        cfg.sceneRender = !cfg.sceneRender;
        AIMP_INFO("[F6] draw during scene pass -> %s (%s)",
                  cfg.sceneRender ? "on" : "off",
                  cfg.sceneRender ? "occlusion possible"
                                  : "always over the top, Present-time");
    }

    if (Pressed(VK_F7))
    {
        cfg.Load();
        AIMP_INFO("[F7] reloaded aimp.ini");
    }

    if (Pressed(VK_F8))
    {
        // less -> greater -> off -> less
        if (!cfg.occlude)                    { cfg.occlude = true;  cfg.depthFunc = "less"; }
        else if (cfg.depthFunc == "less")    { cfg.depthFunc = "greater"; }
        else                                 { cfg.occlude = false; }
        AIMP_INFO("[F8] depth mode -> %s", DepthModeName());
    }

    if (Pressed(VK_F9))
    {
        cfg.occlude = !cfg.occlude;
        AIMP_INFO("[F9] occlusion -> %s", cfg.occlude ? "on" : "off");
    }

    if (Pressed(VK_F10))
    {
        if(GamepadDemoBusy()){GamepadDemoStop();return;}
        const bool enable = !(cfg.debugDummy || cfg.showCharacters);
        cfg.debugDummy = enable;
        cfg.showCharacters = enable;
        if (!cfg.debugDummy) GameState::Get().RemoveSynthetic(2);
        if (enable) EntityTrackScan();
        else GameState::Get().RemoveNpcMarkers();
        AIMP_INFO("[F10] debug dummy + NPC markers -> %s (engine NPC unchanged)", enable ? "on" : "off");
    }

    if (Pressed(VK_F11))
    {
        cfg.debugFakePeer = !cfg.debugFakePeer;
        AIMP_INFO("[F11] orbiting ghost -> %s", cfg.debugFakePeer ? "on" : "off");
    }
}

} // namespace aimp
