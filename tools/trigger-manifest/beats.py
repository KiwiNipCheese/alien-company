"""Story beats that no volume starts (src/game/beat_catalog.h; src/game/beat_relay.cpp, [net] beat_relay).

A beat is an output (entity, output key) whose firing differs between the two machines and whose script
consequences do not. Two families, found by rule in every session level (generate.py runs this per level):

  callback     an NPC's answer, in a mission script (SCRIPT_*): CMD_* / TASK / job callbacks, kills, monitors,
               conversations, NPC-filtered volumes. Only the host simulates NPCs (client replicas are passive), so
               on the client these outputs never fire, or fire at their own time.
  interaction  a device's outcome, in a level section or mission: the pins an archetype drives from its own
               UI_Icon.start / Minigames results, and TerminalContent.selected. They fire only on the machine of the
               player who used the device. DEVICES names the ones this misses (the use point sits deeper: cranks, door
               braces, wall controls), at any depth of the level, with what the device does to itself on the other machine.
  lift         a Lift_logic_Large's or Lift_logic's own outputs (call, going, arrived): with [net] lift_relay the client's lift
               never runs from a press; without it, they are an interaction.
  random       a dice roll: TriggerRandom and its kin in a mission or a level section, and every output of the composites
               that roll inside (DICE: whether an ambient encounter comes, which, how many people, when it is over).
               Each machine rolls its own, so the client met other people than the host had (found in TECH_HUB: four frozen humans no host knew). The host's roll is the only one. Relayed
               when it leads to a story effect or a spawn; a roll of job points or fidgets is the host's NPCs' own.
  sight        "a player looks at it": TriggerCameraViewCone enter/exit. The cone asks this machine's own camera, so only the
               machine of the player who looked went on (the Torrens passing the windows, HAB_AIRPORT M04_Pt01).
               Whoever looks first, it counts for both. TriggerViewCone asks the same when its source is GetCurrentCameraPos.
  together     the scenes that go one way only (together.py): whoever sets one off, the other player is brought along.
  moment       what a level shows once when a player walks in (moments.py): it begins at once for the walker, and for the other one over the link.
  input        "a player presses it": a MonitorActionMap in a mission reads this machine's own pad (HAB_AIRPORT: the blow that
               frees Axel). What it starts is story for both, once per load: whoever strikes, both games go on.

The consequences are walked through the level's own graph (links, aliases, proxies, composite pins, the gates that
read a variable) and each one is put in a category (CATEGORIES). A beat is relayed only when at least one of them has
no channel of its own (STORY); a beat whose every effect is an NPC command, a door, a relayed scene, ... is
listed in the review output only. Player-bound commands make an interaction personal (a pickup): it stays per player.

Classes (beat_policy.h): Host (the host's firing is relayed, the client's own dropped), Shared (the same, and the
client's own firing becomes a request the host fires), Lift (Host with lift_relay, else Shared), Taken (a story pickup:
native for the player who did it, TAKEN's steps on the other machine; the same for a control the player's own hand works,
such as the med bed: the world behind the animation is shared, the hand and camera are not), Exit (the press that takes a level's
exit, exits.py: native where it is pressed; a friend's is told to the host, whose own lift or train then does the same).
"""
import collections
import re

import exits
import holds
import moments
import together

STORY = {'objective', 'speech', 'zone', 'device', 'volume', 'world', 'proxy', 'sight', 'animation'}
# What a player's own device does besides: on the client its script may neither lock nor open a door (access_native.cpp refuses
# the write) nor command an NPC (its replicas are passive), so nothing but the beat brings it to the host.
DEVICE_STORY = STORY | {'door', 'npc'}
CATEGORIES = {
    'objective': 'SetPrimary/SubObjective... (also mirrored by OBJ1; the script behind it is not)',
    'speech': 'Speech and SpeechScript lines', 'zone': 'Zone load/unload', 'device': 'a use/minigame device enabled or closed',
    'volume': 'a player volume enabled or disabled that the client replays or runs itself', 'world': 'other script entities',
    'proxy': 'a proxy of another composite enabled or disabled',
    'sight': "a camera cone started or stopped whose answer is story (it must watch each player's own camera)",
    'npc': 'NPC commands, jobs, spawns (NPC channels)', 'door': 'doors (door channel)', 'lift': 'lifts (LFT1)',
    'scene': 'a host scene (SCN1)', 'movie': 'movies, fades',
    'animation': 'an authored animation of the world (CAGEAnimation, PlayEnvironmentAnimation): no channel carries it', 'player': "the local player's camera, body or HUD",
    'prompt': 'a prompt covered or uncovered by an NPC\'s step',
    'ambient': 'lights, sound, music, effects', 'state': 'script variables', 'exit': 'level exit, mission end, saves'}

NPC_CALLBACKS = {'start_applied', 'stop_applied', 'succeeded', 'failed', 'finished', 'command_started', 'Interrupted', 'killed',
                 'job_completed', 'entered', 'state_set', 'state_unset', 'removed', 'on_aggressive', 'started_aiming',
                 'finished_shooting', 'Aware', 'Unaware', 'Suspicious', 'SearchingArea', 'SearchingLastSensed', 'All_Dead',
                 'All_Unaware', 'dying', 'In_range', 'Out_of_range', 'been_set'}
COMMAND_STARTS = {'apply_start', 'apply_stop', 'kill', 'trigger'}
# Logic nodes a trigger passes through (every output may follow); other types are ends.
LOGIC = {'LogicOnce', 'LogicGate', 'LogicGateAnd', 'LogicGateOr', 'LogicDelay', 'TriggerDelay', 'Counter', 'LogicCounter', 'LogicSwitch',
         'LogicAll', 'LogicPressurePad', 'Logic_MultiGate', 'TriggerSelect', 'TriggerRandom', 'TriggerWeightedRandom',
         'TriggerRandomSequence', 'RandomInt', 'RandomFloat', 'RandomBool', 'Thinker', 'ThinkOnce', 'GlobalEvent', 'SetBool', 'SetFloat',
         'SetInteger', 'SetString', 'SetPosition', 'FloatEquals', 'FloatGreaterThan', 'FloatGreaterThanOrEqual', 'FloatLessThan',
         'FloatLessThanOrEqual', 'IntegerEquals', 'IntegerLessThanOrEqual', 'IntegerGreaterThan', 'IsSpawned', 'PositionDistance',
         'TriggerSequence', 'TriggerObjectsFilter', 'TriggerSimple', 'LogicNot', 'CheckpointRestoredNotify', 'Master'}
VARIABLES = {'VariableBool', 'VariableInt', 'VariableFloat', 'VariableString', 'VariablePosition', 'VariableFlashScreenColour',
             'VariableColour', 'VariableVector', 'VariableEnum', 'VariableEnumString', 'VariableObject'}
AMBIENT = {'Sound', 'SoundObject', 'SoundSetState', 'SoundSetRTPC', 'SoundLoadBank', 'SoundTimelineTrigger', 'MusicTrigger', 'MusicController',
           'SoundPlaybackBaseClass', 'SoundImpact', 'SoundMissionInitialiser', 'DebugText', 'DebugTextStacking', 'DebugPositionMarker',
           'LightReference', 'ParticleEmitterReference', 'EFFECT_DirectionalPhysics', 'RibbonEmitterReference', 'FogSphere', 'SurfaceEffectBox',
           'SimpleWater', 'SmokeCylinder', 'ColourSettings', 'FullScreenOverlay', 'CameraShake', 'ProjectiveDecal', 'ModelReference', 'SetColour', 'FloatModulateRandom'}
PLAYER = {'StealCamera', 'TutorialMessage', 'TriggerCameraViewCone', 'TriggerCameraVolume', 'Force_UI_Visibility', 'FlashInvoke',
          'MonitorActionMap', 'CMD_HolsterWeapon', 'MotionTrackerPing', 'MotionTrackerMonitor', 'Player_Sensor', 'Torch_Control', 'CameraResource',
          'CameraPlayAnimation', 'Player_ExploitableArea', 'WEAPON_GiveToPlayer', 'SetPlayerHasKeycard', 'SetPlayerHasGatingTool', 'AddToInventory',
          'Interaction', 'AchievementMonitor', 'PlayerDeathCounter', 'MapItem', 'UI_Icon', 'UiSelectionBox', 'PopupMessage', 'CollectSevastopolLog', 'CollectIDTag', 'CollectNostromoLog'}
# An NPC's step that covers or uncovers a prompt (Axel stands before the airport lift's panel until he is in the car): the NPC's
# steps run on the host only, so the friend's prompt stayed covered.
PROMPT = {'UiSelectionBox', 'UI_Icon'}
# What a script may ask of the player it binds without taking its body: how it moves, its torch, its weapon away.
LIGHT = {'CHR_LocomotionModifier', 'CHR_TorchMonitor', 'CMD_HolsterWeapon'}
# Direct targets that make an interaction the using player's own (its body, its items, its archive).
PERSONAL = {'CMD_HolsterWeapon', 'Interaction', 'TriggerBindCharacter',
            'WEAPON_GiveToPlayer', 'AddToInventory', 'SetPlayerHasKeycard', 'SetPlayerHasGatingTool'}
COLLECTED = {'CollectSevastopolLog', 'CollectIDTag', 'CollectNostromoLog'}
# Story pickups: the using player's hands, camera and animation are its own, but the story behind them is both players'
# (a client that repaired the hacking tool left the host's next doors shut). Class Taken: it runs natively where it is
# used, and the other machine is given these steps of its script and nothing else. Reviewed by hand against the graph: the story hangs behind the animation, so it cannot be found by cutting it.
# The equipment itself is shared by access_wire.h (Gear, Party). '*': every direct target that is not the player's.
# Not here: body scenes (M10 escape ladder, the TowPlatform suit and mantles, the Torrens bed) and logs.
TAKEN = {
    # The sign-in computer after the cryo sleep: its user's hand presses the screen (the keypad's own Interaction, a level below
    # the button), so the button is its user's and what the screen answers is the beat (OUTCOMES). Shared, it took both players there.
    'M01_Pt01/USE_SignIn.used': ('Sign In.start', 'PTB_InteractTutorial.disable', 'SignIn.trigger'),
    'M07_Pt1/Use_2.used': (                                             # motion tracker
        'PlayerTriggerBox_2.disable', 'Motion_Tracker_2.hide', 'Base_TP_2.hide', 'Monitor_for_scripted_dialogue.apply_stop',
        'NPC_Aggression_Monitor_1.apply_stop', 'SetBool_1.trigger', 'Small_Strip.lgt_all_ON', 'Terminal_Interaction_3.power_on',
        'MotionTracker_MoveDroid.trigger', 'IsDroidAware.trigger', 'MotionTracker_Unload.trigger'),
    'M06_Pt02/Use_1.used': (                                            # revolver
        'Base_2.HideIcon', 'UiSelectionBox_PistolPickup.disable', 'Pistol_Pickup_1.hide', 'keycard_3.enable'),
    'M06_Pt02/Use_2.used': (                                            # hacking tool: repaired at the workbench
        'MapIconGeneric_HackingFixPickup.HideIcon', 'Upgrade_Lvl2.hide', 'Scene_HackToolRepairedAtWorkbench.trigger'),
    'M04_Pt01/Use_distraction.used': (
        '*', 'NPC_ResetSensesAndMemory_1.trigger', 'Convo_1.stop', 'Convo_2.stop', 'LogicDelay_32.trigger', 'LogicDelay_108.trigger',
        'LogicDelay_207.trigger'),
    'ENVIRONMENT_AndroidLab_2/Use_2.used': (                            # hacking tool, level 2
        'MapIconGeneric_HackingFixPickup_1.HideIcon', 'PlayerTriggerBox_3.disable', 'UpdateSubObjective_6.trigger',
        'Player_has_hack_upgrade.set_true', 'PlayerTriggerBox_96.disable'),
    'AndroidTheatre_Section_B_1/TerminalContent_1.selected': ('LogicOnce_2.trigger', 'TerminalContent_1.proxy_disable'),
    'UpperDeck_SectionA_1/TerminalContent_lift_code.selected': ('VariableBool_5.set_true', 'LogicOnce_AlienRevealSetup_1.trigger'),
    'Staff_Section_1/Lingard to Morley PIN CODE.selected': ('Strongbox_1.proxy_enable',),
    'M12_Pt01/Use_PickupCuttingTool_T1.used': (
        'CuttingTool_Tier1_MapIcon.acquire_tool', 'UiSelectionBox_CuttingToolPickup.disable', 'Base_CuttingTool.hide',
        'ToggleFunctionality_1.enable_radial_cutting_info'),
    'ENVIRONMENT_MuthrCore_1/Use_2.used': ('*',),
    'M14_Part_03_1/Use_1.used': (                                       # cutting tool, level 2
        'Use_1.disable_use', 'PlayerTriggerBox_2.disable', 'VariableBool_2.set_false', 'VariableBool_3.set_false',
        'CuttingTool_Tier2_2.acquire_tool'),
    # Not a pickup, but the same case: the player's own hand works it, the world behind the animation is both players'.
    'Torrens_1/Use_2.used': (                                           # the med bed: up or down, again and again
        '*', 'RotateAtSpeed_1.start', 'MoveInTime_1.start', 'LogicDelay_16.trigger'),
    'Bunk_Room_1/Use_ShowerToggle.used': ('SWITCH_ShowerToggle.Up',),
    'M09_Pt02/Use_1.used': ('TinyButton_11.power_off', 'Door_MED_SCI_3.force_open', 'UI_Icon_1.hide'),
    'HospUpper_PRooms_Section_1/Container_SCRIPT_1.taken_item_1': ('LogicKeycardAquired.trigger',),              # Kuhlman's keycard
    'ENVIRONMENT_Airport_1/Shotgun_Corpse_Pickup_1.pickup_collected': ('Shotgun_Corpse_Pickup_1.disable', 'M16Pt01_KeyCard.enable'),
    'M10_E3/Cattleprod_Door_Pickup_1.pickup_collected_1': ('LogicDelay_19.trigger', 'FX_Electrical_Sparks_1.StopSparks'),   # it held a door
    # Two keycards the level waits for (the card itself: access_wire.h Party).
    'M16_Part_01_1/M16Pt01_KeyCard.pickup_collected': ('SetPlayerHasKeycard_1.trigger',),
    'Staff_Section_1/Access Card.pickup_collected': ('SetPlayerHasKeycard_2.trigger',),
    # What a scene of holds.ALONE says while the player who walked in lies there (SCENES): the explosion of mission 14.2. The burning android and the
    # objective come when he has fallen, and the android is let go when he is up again, not while he cannot move.
    'M14_Pt02/CMD_PlayAnimation_3.start_applied': ('LogicDelay_2.trigger',),
    # Small things: the keycard of the showroom's Joe (the card reaches both by access_wire.h, that it was found did not: a second one lay there), and
    # the loot in M33's tunnels that wakes two facehuggers, once for both.
    'M21_Pt01/PickupSpawner_1.collect': ('player_got_keycard.set_true',),
    'M21_Pt01/Android_NPC_showroom_keycard.Item1_Collected': ('player_got_keycard.set_true',),
    'Tunnels_Section_1/GCIP_WorldPickup_5.pickup_collected': ('LogicOnce_2.trigger',),
    'Tunnels_Section_1/GCIP_WorldPickup_6.pickup_collected': ('LogicOnce_2.trigger',),
    'M14_Pt02/CMD_PlayAnimation_1.finished': (
        'ForceAndroidAttack.trigger', 'A1_M1402_AN2_8900.start', 'ROOM EXPLOSION.cancel_load', 'ROOM EXPLOSION.request_unload', 'load_explosionsceneanim.disable'),
    'M25_Pt01_2/Use_2.used': ('VariableBool_60.set_false', 'LogicOnce_51.trigger', 'VariableBool_1.set_true'),   # ion torch
}
# Devices whose use point sits deeper than device_pins looks, or in an archetype CHANNELED hides although no channel carries
# this outcome. By the archetype's last name: {output: (open pin or None, steps)}. Class Shared: whoever does it, it counts for
# both, once until the open pin runs. The output runs the level's script on both machines; the steps are what the device does to
# itself while its player works it, for the machine whose player did not (its look, its prompt, its state). A step is
# '<entity inside the archetype>.<method>', or '.<pin>' of the device. Never the player's camera, hands or items.
# '<entity inside>:<output>': the output of a part of it, when the device does its own work from there (Table::opens then holds
# the open pin, which is another entity's). An open pin '<entity inside>.<output>' is that entity's output. (None,): shared each
# time. None: the rules decide, as for any other outcome.
# 'taken': class Taken, once, the steps are TAKEN's for that very one, else every direct target that is not the player's ('*').
# 'listed': the same, but only the ones TAKEN names (loot is each player's own).
# Outputs of a control its user works alone (TAKEN): they count once and reach both.
OUTCOMES = {'M01_Pt01/KeyPadKeyCard_1': 'key_accepted', 'M13_Pt02/USE_UseWinch': 'used'}      # the winch: one way down for both (holds.py BOTH)
SCENES = {'M14_Pt02/CMD_PlayAnimation_3': 'start_applied', 'M14_Pt02/CMD_PlayAnimation_1': 'finished'}
SMALL = {'M21_Pt01/PickupSpawner_1': 'collect', 'M21_Pt01/Android_NPC_showroom_keycard': 'Item1_Collected', 'Tunnels_Section_1/GCIP_WorldPickup_5': 'pickup_collected',
         'Tunnels_Section_1/GCIP_WorldPickup_6': 'pickup_collected'}
DEVICES = {
    # The crank: complete comes from the button behind the player's animation. IsComplete is what a save keeps.
    'Wall_Generator': {'complete': ('reset_use', (
        'Use_PowerGenerator.disable_use', 'LogicDelay_2.trigger', 'LIGHT_INTERACTIVE01.light_switch_off', 'LIGHT_POWER_04.light_switch_on',
        'LIGHT_POWER_05.light_switch_on', 'LIGHT_POWER_06.light_switch_on', 'IsComplete.set_true', 'LogicDelay_1.trigger', 'MapItem_1.hide_ui'))},
    # A brace on a door: unlocked runs the door's own unlock, which only the host's door may do; the brace stays a solid
    # barrier on the other machine until its own parts are told (Door_Brace_1.hidden turns the barrier off).
    # LogicSwitch_BraceDone and HasBeenUsed are the persistent state: a friend who joins later gets it with the image.
    'Door_Brace': {
        'unlocked': (None, (
            'Door_Brace_1.hide', 'Door_Brace_1.disable', 'Door_Brace_2.show', 'Door_Brace_2.enable', 'LogicSwitch_BraceDone.set_true',
            'HasBeenUsed.set_true', 'VariableBool_1.set_false', 'UI_Icon_1.hide', 'UI_Icon_1.disable', 'UiSelectionBox_1.disable',
            'UiSelectionBox_2.disable', 'MapItem_1.hide_ui')),
        'used_locked': (None, ())},
    # A button, lever, keypad or hack box on a wall (HAB_AIRPORT's ramp). Unlock is what its own mechanism does last: it stores
    # the persistent state and shuts the prompt; the Unlocked it gives again is dropped (spent).
    # Where the level listens to the lever itself (TECH_RND: the two of the distribution conduit, both within one cycle), the pull is a beat
    # of its own: Unlocked also comes when the cycle ends and nobody pulled anything.
    'Wall_Control_Package': {'Unlocked': ('Lock', ('.Unlock',)), 'Interacted': None, 'Door_Mechanism_Front:UseFailed': None,
                             'Door_Mechanism_Front/PullLever:level_is_pulled': ('Lock', ())},
    # The fuse lever: the pulled lever tells the level, puts the unit out and tells its group (UnitUsed: the master's lock counts
    # the units, so a pull must count once on each machine).
    'Electric_Junction': {'Grab_and_pull_1:level_is_pulled': ('use_enable', ('TrunctionUse.disable_use',)), 'started_anim': None},
    # A hack box that is no door's (those are the tool channel's).
    'Hacking_Standalone': {
        'HackSucceeded': ('reset_hacking', ('Completed.set_true', 'MapItem_1.hide_ui', 'UI_Icon.disable', 'PlayerTriggerBox_1.disable')),
        'HackSucceededExited': ('reset_hacking', ()), 'HackFailed': None, 'Started': None, 'enable_idle_vdu': None,
        'enable_success_vdu': None, 'ToolHolstered_1': None},
    'Power_Generator_Control': {'complete': ('reset_use', (
        'Use_PowerGenerator.disable_use', 'LIGHT_INTERACTIVE.light_switch_off', 'LogicDelay_1.trigger', 'LogicSwitch_1.set_false',
        'FX_Central_Pool_8.show', 'FX_Central_Pool_8.start', 'LIGHT_POWER_1.light_switch_on', 'LIGHT_POWER_2.light_switch_on',
        'LIGHT_POWER_3.light_switch_on', 'IsComplete.set_true', 'MapItem_1.hide_ui',
        # its last button and the power going over, from the device itself (3D); one of two of that name is the attract beep
        '#05F1C8B2.start', '#B1100C07.start'))},
    'Wall_B_Generator': {'complete': ('reset_use', ('Use_PowerGenerator.disable_use',))},
    # A vent cover: cut off from outside, or kicked out from inside.
    'Cutting_VentDoor': {
        'Cutting_1:finish_cut': (None, (
            'Cover.hide', 'Cover.disable', 'VectorLinearInterpolateTimed_1.start', 'UI_Icon_1.disable', 'UI_Icon_2.disable',
            'TriggerSequence_1.hide', 'TriggerSequence_1.disable', 'HasUnlockedFromCut.set_true', 'cutting_ventdoor_push.apply_start')),
        'open_vent_from_inside': (None, (
            # The watching machine's cover has long moved with its user's animation (device_stages.h kOpenings) and is not started again. A machine
            # that never got that animation plays the cover's 13 s from here on, late but open in the end: the switch before it does not make it
            # jump ([spawn] remote_stages=0).
            'HasUnlockedFromInside.set_true', 'ventdoor_open.apply_start', 'NavMeshBarrier_1.open', 'NavMeshBarrier_2.close', 'VariableBool_1.set_false',
            'UI_Icon_1.disable', 'UI_Icon_2.disable', 'TriggerSequence_2.hide', 'TriggerSequence_2.disable', 'PlayerTriggerBox_2.disable',
            'PlayerTriggerBox_3.disable', 'UiSelectionBox_1.disable', 'UiSelectionBox_2.disable', 'UiSelectionBox_3.disable',
            'Cover_Cut.detach')),
        'finished_animation': None},
    # The memory units of APOLLO's core: the mission counts them by alias.
    'VDU_Housing_MuthurVent': {'Mini_games_1:on_exit_success': (None, ()), 'Mini_games_2:on_exit_success': (None, ())},
    # The telescope's three consoles: minigames inside a composite of their own.
    'Telescope': {'Mini_games_1:on_success': None, 'Mini_games_2:on_success': None, 'Mini_games_3:on_success': None},
    # A transit station's call box: the train comes for both, until it has left again. Riding it is a level exit.
    'Suicide_Barriers': {'LogicOnce_3:on_success': ('VectorLinearInterpolateSpeed_2.on_finished', ('UI_Icon_1.hide', 'Transit_CallBox.called'))},
    # An engineering platform: its button is dead while it moves.
    'Small_Engineering_Lift': {'TinyButton_2:button_is_pushed': (None, ())},
    'Walkway_Lift_Platform_01': {'Use_1:used': (None, ())},                                    # its gate
    # A door button: it shuts the door, and its own clock on the machine it was pressed on opens it again.
    'TinyButton': {'Force_close': None, 'unlock_door': None, 'button_is_pushed': None},
    # Consoles and terminals: what they tell the level comes at the end of the player's animation.
    'Use_Keyboard': {'AnimFinished': None, 'used': None},
    'Dial_system': {'1_done': None, '2_done': None, 'used_and_ready': None, 'used_but_not_ready': None, 'finished': None},
    'Terminal_Interaction': {'triggered': None, 'closed': None, 'cancelled': None, 'all_data_has_been_read': None},
    'Self_Destruct_Module_01': {
        'LastPlayerAnim_Triggered': None,
        'FinishedLastPlayerAnim': (None, ('SD_ROD_LEFT_TOP.start', 'SD_ROD_RIGHT_TOP.start', 'SD_ROD_LEFT_BOT.start', 'SD_ROD_RIGHT_BOT.start',
                                          '.DisableUse'))},
    'Power_InteractionHousing': {'complete': ('reset_use', ('Use_PowerGenerator.disable_use',))},
    'BatteryContainer': {'LeftBatteryInFinished': None, 'RightBatteryInFinished': None},
    # What is worked by one press and does the rest by itself: the press is the beat.
    'Boombox': {'Use_1:used': (None, ())},                                                     # it draws NPCs, and those are the host's
    'SecurityConveyor': {'Use_1:used': (None, ())}, 'SecurityConveyor_Flipped': {'Use_1:used': (None, ())},
    'AnimatedRecordStorage': {'USE_RecordUnit:used': (None, ())},
    'Microview': {'Used': None}, 'Wall_Terminal': {'Used': None},                              # a map read: one map for both
    # Tools and weapons that tell the level they were taken: the script goes on for both, the thing itself travels by access_wire.h.
    'CuttingTool_Tier1': {'tool_acquired': 'taken'}, 'CuttingTool_Tier2': {'tool_acquired': 'taken'},
    'CuttingTool_Tier3': {'tool_acquired': 'taken'}, 'HackingTool_Tier2': {'tool_acquired': 'taken'},
    'Crowbar': {'tool_acquired': 'taken'}, 'GasMask': {'tool_acquired': 'taken'},
    'Flamethrower_stand': {'pickedup': 'taken', 'Used': 'taken'}, 'Cattleprod_Door_Pickup': {'pickup_collected_1': 'taken'},
    'Shotgun_Corpse_Pickup': {'pickup_collected': 'taken'}, 'WeaponGiveToPlayerPickup_Pistol': {'pickup_collected': 'taken'},
    'WeaponGiveToPlayerPickup_Shotgun': {'pickup_collected': 'taken'}, 'WeaponGiveToPlayerPickup_Flamethrower': {'pickup_collected': 'taken'},
    'WeaponGiveToPlayerPickup_Boltgun': {'pickup_collected': 'taken'}, 'Container_SCRIPT': {'taken_item_1': 'listed'},
    'keycard': {'pickup_collected': 'listed'},
    # The charge on LV-426 (BSP_LV426_PT01): laid by one, and then both hold a detonator (its Thinker spawns it into this machine's own
    # hand and shows the hints), so a partner who leaves with his never keeps the other from going on. Whoever fires first, it counts once.
    # Too close to it dies only who fired it (the script asks this machine's own player).
    'LV426_Explosive': {
        'charges_set': (None, ('USE_PlaceExplosive.disable_use', 'Thinker_DistanceCheck.start')),
        'explosion_triggered': (None, ('AllowUIChange.set_false', 'BIND_KillPlayer_1.trigger', 'Thinker_DistanceCheck.stop', 'Tutorial_GetBack.stop',
                                       'Tutorial_HoldAim.stop', 'Tutorial_HoldShoot.stop', 'StealCam_LookAtExplosion.stop', 'MASTER_Bomb.suspend')),
        'Place_Explosive_Started': None, 'Detonate_Started': None, 'Detonate_stopped': None},
}
# A scene a player's own body plays, again for the other player when that one's turn comes (LV-426: Heyst's leg-up, the beacon): class
# Taken without `once`. The output runs natively where its player is; the other machine runs these steps, named '<entity>.<pin>' in the
# same script. What moves, films or arms the player is never among them.
BODY = {
    # The signal is found: whoever reads it on his own scanner. The latch itself is told, so it counts once on each machine.
    'M13_Pt01/ONCE_FoundSignal.on_success': ('ONCE_FoundSignal.trigger',),
    # The leg-up onto the ledge. The host's Heyst lifts whoever goes (ALL_PairBoost waits for him and for the player), and as soon as
    # that one is up the box below is open again: retail lifts a player who fell down again, and so the second one gets his turn.
    'M13_Pt01/SWITCH_Boost1Use.on_true': ('TraversalPart1.set_false', 'PTB_PairBoostActivate.disable'),
    'M13_Pt01/ANIM_PlyrPairBoost1UpIntro.command_started': ('ALL_PairBoost.Pin1',),
    'M13_Pt01/ANIM_PlyrPairBoost1UpIntro.finished': ('LogicOnce_3.trigger', 'LogicOnce_4.trigger', 'PlayerTriggerBox_10.enable'),
    # The second one: retail's Heyst goes on with the others at once; TURNS brings him back for the second player.
    'M13_Pt01/SWITCH_Boost2Use.on_true': ('TraversalPart2.set_false', 'PTB_PairBoostActivate_1.disable'),
    'M13_Pt01/CMD_HolsterWeapon_5.success': ('ALL_HeystAndPlayer_BoostUp.Pin1',),
    'M13_Pt01/ANIM_Plyr_BoostedUp.finished': ('LogicOnce_5.trigger', 'PTB_PlayerLeaveVicinityOfBoost.enable'),
    # Meeks before the beacon.
    'M13_Pt02/MonitorActionMap_3.on_released_use': ('PTB_PairBoostActivate.disable',),
    'M13_Pt02/ANIM_PlyrPairBoost1UpIntro.command_started': ('ALL_PairBoost.Pin1', 'SetFloat_1.trigger'),
    'M13_Pt02/ANIM_PlyrPairBoost1UpIntro.finished': ('PlayerTriggerBox_10.enable', 'LogicOnce_4.trigger'),
    # The beacon: its prompt stays with the other player until it is off, so nobody waits for one who leaves in the middle.
    'M13_Pt02/USE_InteractBeacon.used': ('Lights Derelic Tunnel ON.trigger', 'BOX_NearWinch.disable'),
    'M13_Pt02/DisableBeacon.DisableBeacon': ('Lighting_Trigger.trigger', 'PTB_LookAtBeacon.disable'),
    'M13_Pt02/DisableBeacon.animation_finished': ('CLRSUBOBJ_DisableBeacon.trigger', 'USE_InteractBeacon.disable_use',
                                                  'PTB_TriggerCheckpointPostBeacon.enable'),
}
# What each player looks at and presses for himself before such a scene. The rules see only the switch behind it, not that it ends in a body.
OWN_INPUT = {'M13_Pt01/TriggerCameraViewCone_1', 'M13_Pt01/TriggerCameraViewCone_2', 'M13_Pt01/MonitorActionMap_3', 'M13_Pt01/ACTIONMAP_Plyr_BoostedUp'}
# An NPC who helps one player up and then goes on without the second: {what he does when he is done: (what brings him back, the BODY
# output that says who went)}. The host drops his going on while the other player is still below (src/game/second_turn.h).
TURNS = {'M13_Pt01/ANIM_Heyst_BoostPlayer.finished': ('TriggerBindCharacter_1.trigger', 'CMD_HolsterWeapon_5.success')}
# Where such a lift sets the player down, when leaving that place shuts a barrier on it: {the same: (the box's step that shuts it, the BODY output that
# says who is up)}. The box is not told that somebody left before both are up (second_turn.h Places).
PLACES = {'M13_Pt01/ANIM_Heyst_BoostPlayer.finished': (('PTB_PlayerLeaveVicinityOfBoost.on_exited', 'CollisionBarrier_4.enable'), 'ANIM_Plyr_BoostedUp.finished')}
# Clocks of a mission that kill "the player" when they run out (src/game/death_clock.h): {the output behind the clock: the pin that starts it anew, or None}. The last
# mission's takes nobody while two play, the Solace's end the game for both; the 17 s to its reactor's door run twice.
CLOCKS = {'M33_Pt01/KILL RIPLEY.on_allowed': None, 'M27_Pt03/TriggerDelay_Explosion2.delayed_trigger': 'SetInteger_5.trigger', 'M27_Pt03/Conduit_Explosion_death.on_success': None,
          'M27_Pt03/TriggerDelay_1.delayed_trigger': 'TriggerDelay_1.trigger'}
# The player nodes that take a view or a body (the cut the other player's machine makes: CUT_TYPES).
CUT_TYPES = {'StealCamera'}
EXIT = {'Checkpoint', 'SwitchLevel', 'DebugCheckpoint', 'DebugCheckpoint_2', 'MissionComplete', 'LevelCompletionTargets'}
MOVIE = {'MoviePlayer', 'ScreenFadeInTimed', 'ScreenFadeOutToBlackTimed', 'ScreenFadeOutToBlack', 'ScreenFadeIn', 'ScreenFadeOutToWhite',
         'ScreenFadeOutToWhiteTimed', 'FadeToBlack'}
ANIMATION = {'CAGEAnimation', 'PlayEnvironmentAnimation'}
OBJECTIVE = {'SetPrimaryObjective', 'SetSubObjective', 'ClearPrimaryObjective', 'ClearSubObjective', 'UpdatePrimaryObjective', 'UpdateSubObjective'}
SPEECH = {'Speech', 'SpeechScript', 'NPC_DynamicDialogue'}
ZONE = {'Zone', 'ZoneLink', 'ZoneExclusionLink', 'FlushZoneCache'}
DATA_PINS = {'characters', 'character', 'filter', 'objects', 'npc_reference', 'reference', 'Marker', 'OptionalMask', 'Killer', 'GEOMETRY',
             'highlight_geometry', 'job', 'specific_character', 'attachment', 'FakePosition', 'focus_position', 'NPC_Coordinator',
             'MissionComposite', 'members', 'Waypoint', 'target_to_face', 'AimTarget', 'StartPos', 'AreaObjects', 'Job', 'InitialTask', 'Target',
             'ItemPosition', 'target_position', 'geometry', 'attached_sound_object', 'composites', 'allow', 'index', 'LHS', 'RHS', 'Input',
             'Result', 'Output', 'sound_bank', 'mission_number', 'player_spawn_position', 'section', 'target', 'text', 'title', 'alt_character', 'speaker',
             'powered_on_reset'}
# Archetypes whose own outcome already has a channel (doors and hacks: door/access/tool; rewire: RWR1; saves; loot; hiding).
CHANNELED = ('Rewire', 'Hacking', 'KeyPad', 'Save_Terminal', 'Container', 'Pickups', 'Blueprint', 'Cutting', 'Door', 'Lift', 'Hiding', 'vent', 'Vent',
             'Ladder', 'Traversal', 'Terminal_Interaction', 'Gas_Volume')


def norm(name):
    return name.replace('/', '\\')


def is_script(name):
    """A composite that is a piece of a level, not a thing placed in it. HAB_SHOPPINGCENTRE keeps two whole sections among the props."""
    return name.startswith(('SCRIPT_', 'LEVEL_Composites\\', 'AYZ\\Levels\\')) or \
        name in ('AYZ\\Municipal\\Feature_Lrg\\Shopping_Center', 'AYZ\\Municipal\\Feature_Lrg\\Transit_Station')


class Level:
    """The level's instance graph. A node is a full id path below the root composite: (ids..., entity id)."""

    through_animations = True      # volumes.py: False. How a scene ends (the fall's harm) says nothing about who may start it

    def __init__(self, comps, paths, volumes, host_scenes):
        """volumes: {(leaf, parent): class} of trigger_catalog.h; host_scenes: {(leaf, parent)} of scene_catalog.h."""
        import generate as g
        self.g, self.comps = g, comps
        self.volumes, self.host_scenes = volumes, host_scenes
        self.where = {}                                      # instance id path -> composite id
        for cid, ps in paths.items():
            for p in ps:
                self.where[tuple(x[1] for x in p)] = cid
        self.redirects = collections.defaultdict(list)       # target node -> proxies and aliases of it (nodes)
        for path, cid in self.where.items():
            for e in comps[cid]['ents'].values():
                if not e['links']:
                    continue
                if e['variant'] == 'PROXY' and e['proxy']:
                    self.redirects[e['proxy']].append(path + (e['id'],))
                elif e['variant'] == 'ALIAS' and e['alias']:
                    self.redirects[path + e['alias']].append(path + (e['id'],))
        self.readers = {}
        self.watched = {}

    def entity(self, node):
        cid = self.where.get(node[:-1])
        return self.comps[cid]['ents'].get(node[-1]) if cid else None

    def resolve(self, node):
        """The entity a node stands for (a proxy's or alias's own target)."""
        for _ in range(4):
            e = self.entity(node)
            if e is None:
                return node, None
            if e['variant'] == 'PROXY' and e['proxy']:
                node = e['proxy']
            elif e['variant'] == 'ALIAS' and e['alias']:
                node = node[:-1] + e['alias']
            else:
                return node, e
        return node, None

    def definition(self, e):
        return norm(self.comps[e['func']]['name']) if e and e['func'] in self.comps else ''

    def pair(self, node):
        return int(node[-1], 16), self.g.parent_hash([int(i, 16) for i in node[:-1]])

    def name(self, node):
        labels = []
        for k in range(max(1, len(node) - 1), len(node) + 1):
            e = self.entity(node[:k])
            labels.append(e['name'] if e else '?')
        return '/'.join(labels)

    def links(self, node, output):
        """[(target node, method)] the output of node drives: its own links, its aliases' and proxies' links."""
        out = []
        for n in [node] + self.redirects.get(node, []):
            e = self.entity(n)
            for sp, t, tp in (e['links'] if e else ()):
                if sp == output and sp not in DATA_PINS and tp not in ('reference', 'npc_reference'):
                    out.append((n[:-1] + (t,), tp))
        return out

    def outputs(self, node):
        seen = []
        for n in [node] + self.redirects.get(node, []):
            e = self.entity(n)
            for sp, _, tp in (e['links'] if e else ()):
                if sp not in DATA_PINS and tp not in ('reference', 'npc_reference') and sp not in seen:
                    seen.append(sp)
        return seen

    def gates_reading(self, node):
        """Logic nodes of the same composite that read variable node (a data pin linked to it)."""
        cid = self.where.get(node[:-1])
        if cid not in self.readers:
            table = collections.defaultdict(set)
            for s in self.comps[cid]['ents'].values():
                for _, t, tp in s['links']:
                    if tp == 'reference':
                        table[t].add(s['id'])
            self.readers[cid] = table
        return [node[:-1] + (i,) for i in self.readers[cid].get(node[-1], ())]

    def sight_is_story(self, node):
        """What this camera cone sees moves the story."""
        if node not in self.watched:
            self.watched[node] = False                       # a cone that starts itself again
            self.watched[node] = any(set(walk(self, node, o)) & STORY for o in self.outputs(node) if o in ('enter', 'exit'))
        return self.watched[node]

    def player_bound(self, comp_path, e, depth=6):
        """A command the local player carries out: the TriggerBindCharacter that starts it binds VariableThePlayer."""
        cid = self.where.get(comp_path)
        ents = self.comps[cid]['ents']
        frontier, seen = {e['id']: COMMAND_STARTS}, {e['id']}
        for _ in range(depth):
            nxt = {}
            for s in ents.values():
                hits = [sp for sp, t, tp in s['links'] if t in frontier and tp in frontier[t]]
                if s['id'] in seen or not hits:
                    continue
                seen.add(s['id'])
                if s['type'] == 'TriggerBindCharacter':
                    if binds_player(ents, s):
                        return True
                else:                                        # PinN_Synced goes on with whoever came in at PinN (two bodies in one scene)
                    synced = {o[:-len('_Synced')] for o in hits if o.endswith('_Synced')} if s['type'] == 'LogicAll' else ()
                    nxt[s['id']] = synced or COMMAND_STARTS
            frontier = nxt
        return False


def binds_player(ents, tbc):
    return any(sp == 'characters' and t in ents and ents[t]['type'] == 'VariableThePlayer' for sp, t, _ in tbc['links'])


def category(level, node, method):
    """(category, follow outputs?) of `method` arriving at node."""
    raw = level.entity(node)
    if raw is not None and raw['variant'] == 'PROXY' and method in ('proxy_enable', 'proxy_disable'):
        _, target = level.resolve(node)
        return ('ambient' if target is None or is_ambient(level, target, method) else 'proxy'), False
    node, e = level.resolve(node)
    if e is None:
        return 'world', False
    kind, name = e['type'], level.definition(e)
    if e['variant'] == 'VARIABLE':
        return ('exit' if e['name'] in ('MissionComplete', 'PreLoadComplete') else 'state'), False
    if e['func'] in level.comps:
        short = name.split('\\')[-1]
        if '\\NPCs\\' in name or '\\Animation\\Tasks\\' in name or '\\Jobs\\' in name or short.endswith('_random_encounter') or \
                short in ('BackstagePlayerDetection', 'AmbientEncounterGrouper', 'SuspiciousItemAlarm', 'RetreatAreaSelector'):
            return 'npc', False
        if method in ('force_open', 'force_close', 'unlock_door', 'lock_door') or '\\Doors\\' in name:
            return 'door', False
        if 'Lift' in short:
            return 'lift', False
        if short in ('MissionComplete', 'SwitchLevel', 'PreStartMissionSetup', 'Checkpoint', 'Debug_Loadout') or 'ItemDistribution' in short:
            return 'exit', False
        if '\\Cameras\\' in name or short in ('PlayerSceneSettings', 'UI_Objective', 'Terminal_Interaction'):
            return 'player', False
        if short == 'AlienNestConsoleRetract':               # its lever is dead until the keyboard gives it power
            return 'device', False
        if is_ambient(level, e, method):
            return 'ambient', False
        if is_item(name):
            return 'player', False
        if short in ('FadeToBlack',) or name.startswith('Cutscenes\\'):
            return 'movie', False
        if is_device(level, e):
            return 'device', False
        return 'world', False
    if kind in VARIABLES:
        return 'state', True
    if kind in ('TriggerBindCharacter', 'TriggerBindAllCharactersOfType'):
        ents = level.comps[level.where[node[:-1]]]['ents']
        return ('player' if binds_player(ents, e) else 'npc'), True
    if kind == 'Convo':                                  # the host's NPCs hold it; its started output is a beat of its own
        return 'npc', False
    if kind in SPEECH:
        return 'speech', True
    if kind.startswith(('CMD_', 'NPC_', 'CHR_')) or kind in ('DespawnCharacter', 'SpawnCharacter', 'WEAPON_GiveToCharacter'):
        return 'npc', kind.startswith('NPC_') and method == 'trigger'
    if kind in OBJECTIVE:
        return 'objective', True
    if kind in ZONE:                                      # a zone of job markers feeds the host's NPCs only
        return ('npc' if e['name'].endswith('_Jobs') else 'zone'), False
    if kind == 'CAGEAnimation' and level.pair(node) in level.host_scenes:
        return 'scene', False
    if kind in MOVIE:
        return 'movie', False
    if kind in ANIMATION:                                 # what it ends in is script too (the ramp's barrier)
        return 'animation', level.through_animations and method not in ('apply_stop', 'stop', 'disable', 'reset')
    if kind == 'TriggerCameraViewCone':                  # what it sees is a beat of its own (family sight)
        return ('sight' if level.sight_is_story(node) else 'player'), False
    if kind in PLAYER:
        return 'player', True
    if kind in EXIT:
        return 'exit', False
    if kind in ('PlayerTriggerBox', 'PlayerUseTriggerBox', 'Box', 'TriggerVolumeFilter', 'CompoundVolume'):
        return ('npc' if level.volumes.get(level.pair(node), 'native') in ('H', 'N') or kind == 'TriggerVolumeFilter' else 'volume'), False
    if kind in AMBIENT or is_ambient(level, e, method):
        return 'ambient', False
    if kind in LOGIC:
        return 'logic', method not in ('reset', 'purge')
    return 'world', False


def player_commands(level, hits):
    """[(node, method, kind)] of what the TriggerBindCharacters among `hits` (a walk's 'player' targets) ask of the local player."""
    out = []
    for t, _ in hits:
        t, e = level.resolve(t)
        if e and e['type'] == 'TriggerBindCharacter':
            for o in level.outputs(t):
                for q, method in level.links(t, o):
                    q, x = level.resolve(q)
                    out.append((q, method, (level.definition(x).split('\\')[-1] or x['type']) if x else '?'))
    return out


def is_item(name):
    """A pickup, a weapon or a tool in the world: whoever uses it takes it."""
    return any(s in name for s in ('\\Weapons\\', '\\Pickups\\', '\\GatingTools\\', '\\Equipment\\'))


def is_ambient(level, e, method):
    name = level.definition(e)
    return method.startswith(('lgt_', 'light_', 'power_on', 'power_off')) and 'CCTV' not in name or \
        any(s in name for s in ('FX_Library', '\\Lights', 'Audio', 'VFX', 'Emissive', 'Haydn', '\\Debug', 'stacking_trigger', '\\VDU', 'Server_Reels', 'Warning_Light')) or e['type'] in AMBIENT


def device_pins(level, cid, cache={}):
    """Outcome pins of a use device: composite outputs its own UI_Icon.start or Minigames results reach."""
    key = id(level.comps), cid
    if key in cache:
        return cache[key]
    ents, pins = level.comps[cid]['ents'], set()
    start = [(e['id'], {'start'}) for e in ents.values() if e['type'] == 'UI_Icon'] + \
            [(e['id'], {'on_success', 'on_failure'}) for e in ents.values() if e['type'] == 'Minigames']
    seen, frontier = set(), start
    while frontier:
        nxt = []
        for eid, outs in frontier:
            for sp, t, tp in ents[eid]['links']:
                if (outs is not None and sp not in outs) or sp in DATA_PINS or tp == 'reference' or t not in ents:
                    continue
                if ents[t]['variant'] == 'VARIABLE':
                    pins.add(ents[t]['name'])
                elif t not in seen and ents[t]['type'] in LOGIC:
                    seen.add(t)
                    nxt.append((t, None))
        frontier = nxt
    cache[key] = pins
    return pins


def is_device(level, e):
    name = level.definition(e)
    if not e['func'] in level.comps or any(s in name.split('\\')[-1] or ('\\' + s) in name for s in CHANNELED):
        return False
    return bool(device_pins(level, e['func']))


def walk(level, node, output, through_state=True, limit=4000):
    """{category: [(node, method)]} of everything the output leads to. through_state: also what the gates that read a
    variable it sets do later (a changed variable decides them, it does not trigger them); without it, only effects the
    beat itself causes."""
    found = collections.defaultdict(list)
    frontier, seen = [(node, output)], {(node, output)}
    steps = 0
    while frontier and steps < limit:
        n, o = frontier.pop()
        steps += 1
        for target, method in level.links(n, o):
            cat, follow = category(level, target, method)
            t, e = level.resolve(target)
            if (t, method) in seen:
                continue
            seen.add((t, method))
            found[cat].append((t, method))
            nexts = []
            if cat == 'state' and e is not None and e['variant'] != 'VARIABLE':
                if through_state:
                    for r in level.gates_reading(t):
                        nexts += [(r, x) for x in level.outputs(r)]
            elif cat == 'state' and e is not None:                     # a composite's own output pin
                up = t[:-1]
                if up:
                    nexts.append((up, e['name']))
            if follow:
                nexts += [(t, x) for x in level.outputs(t)]
            for x in nexts:
                if x not in seen:
                    seen.add(x)
                    frontier.append(x)
    return found


def own_camera(level, node, e):
    """A view cone that looks from this machine's camera (the other type that asks what TriggerCameraViewCone asks)."""
    ents = level.comps[level.where[node[:-1]]]['ents']
    return e['type'] == 'TriggerViewCone' and any(sp == 'source_position' and t in ents and ents[t]['type'] == 'GetCurrentCameraPos' for sp, t, _ in e['links'])


RANDOM = {'TriggerRandom', 'TriggerWeightedRandom', 'TriggerRandomSequence'}
DICE = {'AmbientScriptLoader', 'AmbientScriptMemory', 'AmbientEncounterGrouper', 'RandomDelay'}


def rolls(name):
    """The composite decides by a random number of its own."""
    short = name.split('\\')[-1]
    return short in DICE or short.endswith('_random_encounter')


def spawns(level, causal):
    """The effects put NPCs into the level: the client's own script spawns its replicas."""
    for t, method in causal.get('npc', ()):
        e = level.resolve(t)[1]
        if 'spawn' in method.lower() or (e and (e['type'] == 'SpawnCharacter' or rolls(level.definition(e)))):
            return True
    return False


def npc_filter(ents, tvf):
    """The TriggerVolumeFilter accepts NPCs only (no player filter among its filters)."""
    todo, types, seen = [tvf], set(), set()
    while todo:
        e = todo.pop()
        for sp, t, _ in e['links']:
            if sp.startswith('filter') and t in ents and t not in seen:
                seen.add(t)
                types.add(ents[t]['type'])
                todo.append(ents[t])
    # "A character, and not a player" (LV-426: the crew coming through the blown rock).
    if types == {'FilterAnd', 'FilterIsACharacter', 'FilterNot', 'FilterIsAPlayer'}:
        return True
    return bool(types & {'FilterIsCharacter', 'FilterIsCharacterClass', 'FilterIsEnemyOfPlayer', 'FilterIsCharacterClassCombo'}) and \
        not types & {'FilterIsAPlayer', 'FilterIsLocalPlayer', 'FilterIsPhysics'}


def callback_outputs(level, path, ents, e):
    """Outputs of e that report an NPC's own doing (empty: not a callback source)."""
    kind, name = e['type'], level.definition(e)
    labels = [o for o in level.outputs(path + (e['id'],))]
    if e['variant'] == 'PROXY':
        return []                                        # its target is the source
    if e['func'] in level.comps:
        if '\\Animation\\Tasks\\' in name or '\\Jobs\\' in name:
            return labels
        if '\\NPCs\\' in name:                           # a replica spawns and despawns on the client itself
            return [o for o in labels if o in ('killed', 'dying', 'dead')]
        return []
    if kind is None:
        return []
    if kind == 'Convo':
        return labels
    if kind == 'TriggerVolumeFilter':
        return labels if npc_filter(ents, e) else []
    if kind == 'NPC_Highest_Awareness_Monitor':          # its Target the player: this machine's own player (tension)
        if any(sp == 'Target' and t in ents and ents[t]['type'] == 'VariableThePlayer' for sp, t, _ in e['links']):
            return []
    if kind == 'NPC_SuspiciousItem':
        return [o for o in labels if o == 'entered']
    if kind.startswith(('CMD_', 'NPC_', 'CHR_')):
        if kind == 'CMD_HolsterWeapon' or level.player_bound(path, e):
            return []
        return [o for o in labels if o in NPC_CALLBACKS]
    return []


def npc_openings(level):
    """Mission openings (PreStartMissionSetup counts what has to be ready, then lets the player go: fade in, camera free) that wait for an NPC to sit down or the like,
    a task of the level's own that the mission only names by proxy: {node}. A replica never does it by itself, so the friend stayed held in the dark for good
    (mission 14.1, behind the flashback: Marlow and Waits sit)."""
    comps, waits = level.comps, set()
    setup = {cid for cid in comps if norm(comps[cid]['name']).endswith('\\PreStartMissionSetup')}
    if not setup:
        return waits
    for path, cid in level.where.items():
        for e in comps[cid]['ents'].values():
            if e['variant'] != 'FUNCTION' or e['func'] not in comps or not re.search(r'\\Animation\\Tasks\\|\\Jobs\\', level.definition(e)):
                continue
            node = path + (e['id'],)
            frontier = [(node, o) for o in level.outputs(node)]
            seen = set(frontier)
            while frontier:
                for t, m in level.links(*frontier.pop()):
                    t, x = level.resolve(t)
                    if x is None:
                        continue
                    if x['func'] in setup and m == 'Input':
                        waits.add(t)
                    elif x['type'] in ('LogicDelay', 'LogicOnce'):
                        new = {(t, o) for o in level.outputs(t)} - seen
                        seen |= new
                        frontier += new
    return waits


def short_name(level, node, output):
    return '/'.join(level.name(node).split('/')[-2:]) + '.' + output


def build(comps, paths, volumes, host_scenes, inner_lifts=()):
    """Every candidate beat of the level, classified: dicts with leaf, parent, output, key, cls, family, cats, name, close, cuts."""
    level = Level(comps, paths, volumes, host_scenes)
    rows = []

    def add(node, output, family, e, both=False, device=None, holder=None, arrival=False, single=False):
        reach = walk(level, node, output)
        causal = walk(level, node, output, through_state=False)
        cats = {c for c in reach if c != 'logic'}
        # A door that opens because a player looks (HAB_AIRPORT M04_Pt01, SCI_ANDROIDLAB M21_Pt01) is left out: relaying it (STORY | {'door'} for the families
        # 'sight' and 'input') has never been seen to work, look_door_*_client found the doors open before anybody looked. As in 0.10.23.
        # A door that opens because a player looks (HAB_AIRPORT M04_Pt01, SCI_ANDROIDLAB M21_Pt01): only the host's script may open it.
        story = cats & (DEVICE_STORY if family == 'interaction' else STORY | {'door'} if family in ('sight', 'input') else STORY)
        if family == 'callback' and any((level.resolve(t)[1] or {}).get('type') in PROMPT and m in ('enable', 'disable') for t, m in causal.get('player', ())):
            cats, story = cats | {'prompt'}, story | {'prompt'}
        key = None
        for n in [node] + level.redirects.get(node, []):
            x = level.entity(n)
            if x and output in x['outids']:
                key = x['outids'][output]
        direct, steps = [level.resolve(t) for t, _ in level.links(node, output)], []
        taken = {level.resolve(t)[1]['type'] for t, _ in causal.get('player', ())}
        # A minigame that is a part of a device (holder) shuts itself however the device words its success.
        close, opened = device_gates(level, e, 'on_success' if holder and output == 'on_exit_success' else output) if family == 'interaction' else (None, None)
        once, opener = close is not None, None                 # opener: the open pin is another entity's than the row's
        scene = together.SCENES.get(level.pair(node))
        if scene and scene.output == output:
            cls, why, once, close, opened = 'Shared', '', True, None, None
            if isinstance(device, tuple) and device[1]:              # a control on a wall: what it does to itself, for the machine that did not work it
                steps = device_steps(level, *(holder or (node, e)), device[1])
        elif family == 'moment':
            cls, why, once = 'Shared', '', True
        elif both:
            cls, why = 'Shared', ''
        elif arrival:
            cls, why = 'Lift', ''
        elif device == 'opening':
            cls, why = 'Host', ''
        elif device == 'body':
            steps, cls, why, once = body_steps(level, node, output, BODY[short_name(level, node, output)]), 'Taken', '', False
        elif device in ('taken', 'listed'):
            steps = taken_steps(level, node, output, ('*',) if device == 'taken' and causal.keys() & DEVICE_STORY else ())
            cls, why = ('Taken', '') if steps else ('skip', 'personal: it drives or rewards the player who used it')
            once = True
        elif device is not None:
            names = device[1]
            if device[0] or not close:                             # else its own: a use that shuts itself
                opened, close = device[0], None
            root, whole = holder or (node, e)
            if opened and '.' in opened:
                [(opener, opened)] = device_steps(level, root, whole, (opened,))
            elif opened and holder and not close:
                opener = root
            cls, why, once, steps = 'Shared', '', bool(names or opened), device_steps(level, root, whole, names) if names else []
        elif family == 'interaction' and (taken & COLLECTED or any(personal(level, n, x) for n, x in direct if x) or
                                          any(is_interaction(level, t, m) for t, m in level.links(node, output))):
            steps = taken_steps(level, node, output)
            cls, why = ('Taken', '') if steps else ('skip', 'personal: it drives or rewards the player who used it')
        elif family in ('sight', 'input') and '/'.join(level.name(node).split('/')[-2:]) in OWN_INPUT:
            cls, why = 'skip', "each player's own look and button"
        elif any(family == 'interaction' or kind not in LIGHT for _, _, kind in player_commands(level, causal.get('player', ()))):
            cls, why = 'skip', "it commands the player's own body"
        elif 'exit' in causal and family == 'lift':
            cls, why = 'skip', 'level exit: the level transition owns it'
        elif family == 'random' and not story and spawns(level, causal):
            cls, why = 'Host', ''
        elif not story and family == 'callback' and output == 'killed' and spawns(level, reach):
            # The death decides whom the level makes (again): at once, or later through a variable (M07's two upstairs Joes after
            # Cutscene_15). A replica dies without this output of its own, so the friend's script would think that it still lives.
            cls, why = 'Host', ''
        elif not story:
            cls, why = 'skip', 'every effect has its own channel' if cats - {'ambient', 'state'} else 'ambience only'
        else:
            cls, why = {'callback': 'Host', 'random': 'Host', 'interaction': 'Shared', 'sight': 'Shared', 'input': 'Shared', 'lift': 'Lift'}[family], ''
        once = once or single
        cuts = sorted({level.pair(level.resolve(t)[0]) for t, m in causal.get('player', ())
                       if level.resolve(t)[1]['type'] in CUT_TYPES and m == 'start'}) if cls not in ('skip', 'Taken') else []
        rows.append({'node': node, 'leaf': level.pair(node)[0], 'parent': level.pair(node)[1], 'output': output, 'key': key, 'cls': cls, 'why': why,
                     'family': family, 'cats': sorted(cats), 'name': level.name(node), 'cuts': cuts,
                     'close': close, 'open': opened, 'once': once, 'reach': reach, 'steps': steps,
                     'opener': level.pair(opener) if opener else None})
    openings = npc_openings(level)
    level.shown = moments.find(level, volumes)
    for path, cid in level.where.items():
        comp = comps[cid]
        name = norm(comp['name'])
        mission = name.startswith('SCRIPT_')
        scene = mission or name.startswith('Cutscenes\\')       # a scene kept in a composite of its own: its NPCs' answers end it
        script = is_script(name)
        for e in comp['ents'].values():                      # at any depth: a control inside a strongbox is one too
            spec = DEVICES.get(level.definition(e).split('\\')[-1]) if e['variant'] == 'FUNCTION' else None
            for output, device in (spec or {}).items():
                node, inside = path + (e['id'],), comps[e['func']]['ents'].values()
                if ':' in output:
                    part, output = output.split(':')
                    at = node
                    for step in part.split('/'):                   # '<part>/<part of it>:<output>': only where the level itself listens to it
                        x = next((x for x in comps[level.entity(at)['func']]['ents'].values() if x['name'] == step and x['variant'] == 'FUNCTION'), None) if at else None
                        at = at + (x['id'],) if x else None
                    if at and output in (level.outputs(at) if '/' not in part else heard_outside(level, at, node)):
                        add(at, output, 'interaction', level.entity(at), device=device, holder=(node, e))
                    continue
                # TECH_COMMS has scenery of the same name (Technical\Feature_Sml\Wall_Generator): no pin, nothing to use.
                pins = {x['name'] for x in inside if x['variant'] == 'VARIABLE'}
                part = path and level.entity(path)                 # the button of a device that has a row of its own
                if part and any(k.startswith(e['name'] + ':') for k in DEVICES.get(level.definition(part).split('\\')[-1], ())):
                    continue
                if output in pins and (isinstance(device, tuple) and any(device) or output in level.outputs(node)):
                    add(node, output, 'interaction', e, device=device)
            # A prompt the story asks "has the player seen it" about (ENG_REACTORCORE: the vent that needs the ion torch).
            node = path + (e['id'],)
            if e['type'] == 'UI_Icon' and e['variant'] == 'FUNCTION' and path and 'highlight' in heard_outside(level, node, path) and set(walk(level, node, 'highlight')) & STORY:
                add(node, 'highlight', 'sight', e, single=True)          # it comes with every frame the prompt is looked at
        if scene and not mission:
            for e in comp['ents'].values():
                if e['variant'] == 'FUNCTION':
                    for o in callback_outputs(level, path, comp['ents'], e):
                        add(path + (e['id'],), o, 'callback', e)
        if not script:
            continue
        for e in comp['ents'].values():
            node = path + (e['id'],)
            if e['variant'] != 'FUNCTION':
                continue
            if mission and node in openings:
                add(node, 'LevelLoaded', 'callback', e, device='opening')
            for o in level.outputs(node) if mission else ():
                if short_name(level, node, o) in BODY:
                    add(node, o, 'input', e, device='body')
            outcome = OUTCOMES.get('/'.join(level.name(node).split('/')[-2:]))
            if outcome:
                add(node, outcome, 'interaction', e, device=(None, ()), single=True)
            told = (SCENES | SMALL).get('/'.join(level.name(node).split('/')[-2:]))
            if told:
                add(node, told, 'interaction', e, device='listed')
            if e['type'] in ('PlayerTriggerBox', 'PlayerUseTriggerBox') and level.pair(node) in together.SCENES:
                add(node, together.SCENES[level.pair(node)].output, 'together', e)
            if level.shown.get(node, '') is None:
                add(node, 'on_entered', 'moment', e)
            if e['type'] == 'TriggerCameraViewCone':
                for o in level.outputs(node):
                    if o in ('enter', 'exit'):
                        add(node, o, 'sight', e)
            if mission and own_camera(level, node, e):
                for o in level.outputs(node):
                    if o in ('enter', 'exit'):
                        add(node, o, 'sight', e)
            if mission and e['type'] == 'MonitorActionMap':
                for o in level.outputs(node):
                    if o.startswith(('on_pressed', 'on_released')) and short_name(level, node, o) not in BODY:
                        add(node, o, 'input', e, single=True)
            # The torch, asked for by a mission (Axel's "turn it off", the Joe in the triage that sits up): this machine's own player only.
            if mission and e['type'] == 'CHR_TorchMonitor' and 'torch_on' in level.outputs(node) and level.player_bound(path, e) and \
                    set(walk(level, node, 'torch_on', through_state=False)) & (STORY - {'sight'}):
                add(node, 'torch_on', 'input', e, single=True)
            if e['type'] in RANDOM:
                for o in level.outputs(node):
                    if re.fullmatch(r'Random_\d+|All_triggered', o):
                        add(node, o, 'random', e)
            elif e['func'] in comps and rolls(level.definition(e)):
                for o in level.outputs(node):
                    add(node, o, 'random', e)
            if mission:
                for o in callback_outputs(level, path, comp['ents'], e):
                    if short_name(level, node, o) not in BODY:
                        add(node, o, 'callback', e)
            # An NPC at a console in a level section moves the level too (TECH_RND: the Joe that runs the distribution conduit makes the levers live).
            elif e['func'] in comps and re.search(r'\\Animation\\Tasks\\.*TASK_', level.definition(e)):
                for o in callback_outputs(level, path, comp['ents'], e):
                    if set(walk(level, node, o)) & STORY:
                        add(node, o, 'callback', e)
            # A scene both games play stands still until its button is pressed: one press moves it on for both.
            if e['type'] == 'ButtonMashPrompt' and any(m == 'resume' for _, m in level.links(node, 'on_success')):
                add(node, 'on_success', 'interaction', e, device=(None, ()))
            if e['type'] == 'TerminalContent':
                if 'selected' in level.outputs(node):
                    add(node, 'selected', 'interaction', e)
            elif e['func'] in comps and level.definition(e).split('\\')[-1] in ('Lift_logic_Large', 'Lift_logic'):
                for o in level.outputs(node):
                    add(node, o, 'lift', e)
                # The car has come to a floor (by a ride or a call): what unlocks, shows and hides the call buttons. A client's own lift
                # never moves, while its doors follow the host's and lock their floor's button (lift_androidlab_call).
                arrive = [x for x in comps[e['func']]['ents'].values() if x['type'] == 'LogicDelay' and re.match(r'[123] Powered', x['name'])]
                assert len(arrive) == 3, level.name(node)
                for x in arrive if level.pair(node + ('0',))[1] in inner_lifts else ():
                    add(node + (x['id'],), 'triggered', 'lift', x, arrival=True)
            elif e['func'] in comps and is_device(level, e) and level.definition(e).split('\\')[-1] not in DEVICES:
                pins = device_pins(level, e['func'])
                # A suit locker replaces its user's player body (DespawnPlayer): one level has one Ripley, so whoever uses it
                # puts it on (or takes it off) for both (game/player_swap.h). Its own prompt is the beat: `used` only tells the level.
                if level.definition(e).endswith('\\SuitCupboard'):
                    for icon in comps[e['func']]['ents'].values():
                        if icon['type'] == 'UI_Icon' and 'start' in level.outputs(node + (icon['id'],)):
                            add(node + (icon['id'],), 'start', 'interaction', icon, both=True)
                for o in level.outputs(node):
                    if o in pins:
                        add(node, o, 'interaction', e)
    level.exits = add_exits(level, rows)
    rows.sort(key=lambda r: (r['leaf'], r['key'] or 0, r['parent']))
    return rows, level


def heard_outside(level, node, holder):
    """Outputs of a part of an archetype that something outside the archetype's instance `holder` listens to, by alias or proxy."""
    return {sp for n in level.redirects.get(node, []) if n[:len(holder)] != holder for sp, _, tp in level.entity(n)['links']
            if sp not in DATA_PINS and tp not in ('reference', 'npc_reference')}


def add_exits(level, rows):
    """The presses that take a level's exits (exits.py), and the trains that stay in their level. Returns the exits."""
    def row(node, output, cls, steps, name_holds=()):
        e = level.entity(node)
        rows.append({'node': node, 'leaf': level.pair(node)[0], 'parent': level.pair(node)[1], 'output': output, 'key': None, 'cls': cls, 'why': '',
                     'family': 'exit', 'cats': ['exit' if cls == 'Exit' else 'objective'], 'name': level.name(node), 'cuts': [], 'close': None, 'open': None,
                     'once': False, 'reach': {}, 'steps': [], 'outs': steps, 'heldOuts': list(name_holds), 'opener': None})
        assert e['type'] in ('CMD_PlayAnimation', 'PlayerUseTriggerBox') or level.definition(e).endswith(exits.SHUTTLE), level.name(node)
    presses, found, inner = exits.find(level)
    for r in presses:
        row(r['node'], r['output'], 'Exit', r['steps'], r['holds'])
    # A train between two stations of one level (HAB_CORPORATEPENT) moves only who rides it; what the level is told of the ride is for both.
    for node in inner:
        if 'Player_is_leaving_on_train' in level.outputs(node):
            row(exits.named(level, node, 'UTB_Transition'), 'on_use', 'Taken', [(node, 'Player_is_leaving_on_train', True)])
    return found


def taken_steps(level, node, output, names=()):
    """[(node, method)] the other machine runs for a story pickup (TAKEN); when the output is none. All or nothing."""
    names = TAKEN.get('/'.join(level.name(node).split('/')[-2:]) + '.' + output, names)
    if not names:
        return []

    def target(t):
        # A proxy is an entity of its own (proxy_enable is its pin); an alias is only another name.
        e = level.entity(t)
        return t if e is not None and e['variant'] == 'PROXY' else level.resolve(t)[0]
    direct, found, order = [], {}, [(node, output)]
    seen = set(order)
    for n, o in order:                                                  # breadth first: the nearest entity of a name
        for t, m in level.links(n, o):
            r, e = level.resolve(t)
            if e is None:
                continue
            if n == node:
                items = e['type'] == 'LogicOnce' and any((level.resolve(x)[1] or {}).get('type') in COLLECTED for x, _ in level.links(r, 'on_success'))
                if not items and not personal(level, r, e) and category(level, t, m)[0] not in ('player', 'ambient', 'movie'):
                    direct.append((target(t), m))
            found.setdefault(level.name(r).split('/')[-1] + '.' + m, (target(t), m))
            for x in level.outputs(r):
                if (r, x) not in seen and len(order) < 20000:
                    seen.add((r, x))
                    order.append((r, x))
    out = []
    for name in names:
        if name == '*':
            out += direct
        elif name in found:
            out.append(found[name])
        else:
            return []
    return list(dict.fromkeys(out))


def body_steps(level, node, output, names):
    """[(node, method)] of a BODY row: entities of the same script by name, of several the one the output itself drives. Anything else
    is a mistake."""
    own = {t[-1] for t, _ in level.links(node, output)}
    out = []
    for name in names:
        entity, method = name.rsplit('.', 1)
        found = [x for x in level.comps[level.where[node[:-1]]]['ents'].values() if x['name'] == entity]
        found = [x for x in found if x['id'] in own] if len(found) > 1 else found
        assert len(found) == 1, (level.name(node), name, len(found))
        out.append((node[:-1] + (found[0]['id'],), method))
    return out


def device_steps(level, node, e, names):
    """[(node, method)] of a DEVICES entry for this instance."""
    inside = level.comps[e['func']]['ents'].values()
    out = []
    for name in names:
        entity, method = name.rsplit('.', 1)
        # '#<id>': one of several of the same name
        found = [node] if not entity else [node + (x['id'],) for x in inside if (x['id'] == entity[1:] if entity[0] == '#' else x['name'] == entity) and x['variant'] == 'FUNCTION']
        assert found, f'{level.name(node)}: no {entity}'
        out += [(t, method) for t in found]
    return out


def is_interaction(level, target, method):
    """A direct target whose pin starts an Interaction inside it: it walks the local player there and plays its hands."""
    node, e = level.resolve(target)
    inside = (level.comps.get(e['func']) or {}).get('ents', {}) if e else {}
    pin = next((x for x in inside.values() if x['variant'] == 'VARIABLE' and x['name'] == method), None)
    return bool(pin) and any((inside.get(t) or {}).get('type') == 'Interaction' and m == 'start_interaction' for _, t, m in pin['links'])


def personal(level, node, e):
    """A direct target that makes an interaction the using player's own: its body, its hands, its items."""
    name = level.definition(e)
    if name:
        return is_item(name) or name.endswith('\\PlayerSceneSettings')
    if e['type'] == 'TriggerBindCharacter':
        return binds_player(level.comps[level.where[node[:-1]]]['ents'], e)
    return e['type'] in PERSONAL


def device_gates(level, e, output):
    """(close, open) input pins of a device that shuts itself after `output`: the machine whose player did not use it is
    closed the same way, and the open pin makes the output possible again. (None, None): it stays usable."""
    if e['func'] not in level.comps:
        return None, None
    ents = level.comps[e['func']]['ents'].values()
    inputs = {x['name'] for x in ents if x['variant'] == 'VARIABLE'}

    def flag(pin):
        v = e['params'].get(pin)
        if v is None:
            x = next((x for x in ents if x['variant'] == 'VARIABLE' and x['name'] == pin), None)
            v = x['params'].get(pin) if x else None
        return bool(v) and str(v[1]) == 'True'
    if 'disable_use' in inputs and output in ('used', 'AnimFinished') and flag('use_once'):
        return 'disable_use', 'enable_use'
    if 'Disable_mini_games' in inputs and (output == 'on_success' or flag('disable_on_fail')):
        return 'Disable_mini_games', 'Enable_mini_games'
    return None, None


OPENS = ('enable', 'enable_use', 'unlock', 'unlock_door', 'force_open', 'switch_on', 'request_open', 'allow', 'proxy_enable')
TELEPORT = 'MOVE -> 6'


def stuck_walks(level):
    """NPC walks the story hangs on: a CMD_GoTo in a mission that starts itself again when it fails and whose arrival alone opens a
    box, a device or a door. Retail tries for ever (Axel on his way to the two-man switch); the host lets such a walk count as arrived
    after a while (beat_policy.h Stuck). A walk with another way to the same thing (a teleport box, a fallback) is left alone."""
    into = collections.defaultdict(list)
    for path, cid in level.where.items():
        for e in level.comps[cid]['ents'].values():
            for sp, t, tp in e['links']:
                if tp in OPENS:
                    into[level.resolve(path + (t,))[0]].append((level.resolve(path + (e['id'],))[0], sp))
    out = []
    for path, cid in level.where.items():
        if not norm(level.comps[cid]['name']).startswith('SCRIPT_'):
            continue
        for e in level.comps[cid]['ents'].values():
            node = path + (e['id'],)
            if e['variant'] != 'FUNCTION' or e['type'] != 'CMD_GoTo' or e['params'].get('move_type', ('', ''))[1] == TELEPORT or \
                    not any(level.resolve(t)[0] == node and m == 'apply_start' for t, m in level.links(node, 'failed')) or \
                    'succeeded' not in e['outids'] or level.player_bound(path, e):
                continue
            reach = walk(level, node, 'succeeded', through_state=False)
            behind = {t for hits in reach.values() for t, _ in hits} | {node}
            sole = [t for c in ('volume', 'device', 'door') for t, m in reach.get(c, ()) if m in OPENS and
                    all(s in behind or DEBUG.search(level.name(s)) for s, _ in into[t])]
            if sole:
                out.append({'leaf': level.pair(node)[0], 'parent': level.pair(node)[1], 'failed': e['outids']['failed'],
                            'succeeded': e['outids']['succeeded'], 'name': level.name(node), 'opens': sorted({level.name(t) for t in sole})})
    return sorted(out, key=lambda w: (w['leaf'], w['parent']))


DEBUG = re.compile(r'debug|SHORTCUT|dbg|StartMission|for_testing', re.I)


def step_reach(level, steps):
    """What a story pickup's steps lead to (walk), the steps themselves included."""
    found = collections.defaultdict(list)
    for t, m in steps:
        cat, follow = category(level, t, m)
        found[cat].append((level.resolve(t)[0], m))
        for output in level.outputs(t) if follow else ():
            for c, targets in walk(level, t, output).items():
                found[c] += targets
    return found


def probes(level, rows):
    """Script latches and objectives the relayed beats lead to: (pair, counted output, name). Their firing counts on the
    two machines are how the twin scenarios tell that both scripts went the same way once (status `beats.probes`)."""
    out = {}
    for r in rows:
        if r['cls'] == 'skip':
            continue
        reach = step_reach(level, r['steps']) if r['cls'] == 'Taken' else r['reach']
        for cat in ('logic', 'objective'):
            for t, _ in reach.get(cat, ()):
                e = level.entity(t)
                if e['type'] == 'LogicOnce' or e['type'] in OBJECTIVE:
                    out[level.pair(t)] = ('on_success' if e['type'] == 'LogicOnce' else 'triggered', level.name(t))
    return [{'leaf': p[0], 'parent': p[1], 'output': o, 'name': n} for p, (o, n) in sorted(out.items())]


def pin_ids(comps):
    """Pin label -> its ShortGuid, from every link of the level."""
    ids = {}
    for c in comps.values():
        for e in c['ents'].values():
            ids.update(e['outids'])
            ids.update(e['inids'])
    return ids


# What the level does when a save was restored and a friend's game must do too, although the host never did: it only puts a look back
# that the load does not (a cut panel, an egg, a clip plane).
LOOKS = {'PlayEnvironmentAnimation': {'apply_start', 'apply_stop'}, 'ClipPlanesController': None}
# Kept by hand: the level needs it to stand where the save says, and ends up in the state of the finished scene.
RESTORED_KEPT = {'M22_Pt01_1/CheckpointRestoredNotify_1': 'raises the core again and opens the ladder behind it (Core_Reset_Zone)'}


def restored(level):
    """[(node, output, name, why kept or '')] of every CheckpointRestoredNotify that drives something (game/restored_scripts.h)."""
    out = []
    for path, cid in level.where.items():
        for e in level.comps[cid]['ents'].values():
            if e['type'] != 'CheckpointRestoredNotify' or e['variant'] != 'FUNCTION':
                continue
            node = path + (e['id'],)
            for output in level.outputs(node):
                ends, frontier, seen = set(), [(node, output)], set()
                while frontier and len(seen) < 400:             # the nearest effects, through logic only
                    at = frontier.pop()
                    if at in seen:
                        continue
                    seen.add(at)
                    for t, method in level.links(*at):
                        t, x = level.resolve(t)
                        if x is None:
                            continue
                        pin = next((v for v in level.comps[x['func']]['ents'].values() if v['variant'] == 'VARIABLE' and v['name'] == method), None) \
                            if x['func'] in level.comps else None
                        if pin:                                     # what the thing does with it (an egg shows itself open)
                            frontier.append((t + (pin['id'],), method))
                        elif x['type'] in LOGIC and method in ('trigger', 'start') and x['type'] not in ('LogicOnce', 'Counter', 'LogicCounter'):
                            frontier += [(t, o) for o in level.outputs(t)]
                        else:
                            ends.add((x['type'], method, is_ambient(level, x, method)))
                look = all(a or (k in LOOKS and (LOOKS[k] is None or m in LOOKS[k])) for k, m, a in ends)
                name = level.name(node)
                why = 'it only puts a look back' if look else RESTORED_KEPT.get(name, '')
                out.append((node, output, name, why))
    return sorted(out, key=lambda r: level.pair(r[0]))


def generate(comps, paths, volumes, host_scenes, inner_lifts=()):
    """(rows, probes, Level) of one level, with pin ids."""
    rows, level = build(comps, paths, volumes, host_scenes, inner_lifts)
    ids = pin_ids(comps)
    for r in rows:
        r['key'] = r['key'] or ids.get(r['output'])          # an output no link of the level uses
        r['closeKey'], r['openKey'] = ids.get(r['close'], 0) if r['close'] else 0, ids.get(r['open'], 0) if r['open'] else 0
        r['stepKeys'] = [(level.pair(t), ids[m], False) for t, m in r['steps']] + [(level.pair(t), ids[m], fires) for t, m, fires in r.get('outs', ())]
        assert r['cls'] == 'skip' or (r['key'] and (not r['close'] or (r['closeKey'] and r['openKey']))), (r['name'], r['output'])
    rows.sort(key=lambda r: (r['leaf'], r['key'] or 0, r['parent']))    # with the keys filled in above: the DLL searches it
    relayed = [(r['leaf'], r['key'], r['parent']) for r in rows if r['cls'] != 'skip']
    assert len(relayed) == len(set(relayed)), 'an output has two rows'
    level.walks = stuck_walks(level)
    level.alone = holds.apply(level, rows, ids, volumes)
    level.together = [r for r in rows if r['cls'] != 'skip' and (r['leaf'], r['parent']) in together.SCENES and r['output'] == together.SCENES[r['leaf'], r['parent']].output]
    together.check({(r['leaf'], r['parent']): r['name'] for r in level.together})
    level.moments = moments_of(level, rows, ids)
    level.over = {}                                          # together.py until: the row that ends a scene's `behind`
    for r in level.together:
        until = together.SCENES[r['leaf'], r['parent']].until
        if until:
            level.over[r['leaf'], r['parent']], = [(x['leaf'], x['parent'], x['output']) for x in rows if x['cls'] != 'skip' and x['once'] and
                                                   '/'.join(x['name'].split('/')[-2:]) + '.' + x['output'] == until]
    turns_test(level, ids)
    clocks_test(level, ids)
    found = probes(level, rows)
    for p in found:
        p['key'] = ids[p['output']]
    level.exits = [{'exit': level.g.parent_hash([int(i, 16) for i in x['exit']]), 'press': x['press'] and (level.pair(x['press']['node']), ids[x['press']['output']]),
                    'pair': level.pair(x['sign'][0]), 'sign': ids[x['sign'][1]], 'rest': ids[x['rest'][0]], 'fires': x['rest'][1], 'name': level.name(x['exit'])}
                   for x in level.exits]
    level.restored = [{'pair': level.pair(n), 'key': ids[o], 'name': name, 'kept': why} for n, o, name, why in restored(level)]
    return rows, found, level


def holds_of(level):
    import volumes
    return volumes.rules(level)


def moments_of(level, rows, ids):
    """[{'row', 'at', 'story', 'told': [(row, ms)], 'seen': (pair, key) or None, 'shuts': [(pair, key, room)],
    'loud': [(pair, key, room, steps)]}] of the level's moments (moments.py)."""
    named = {'/'.join(r['name'].split('/')[-2:]) + '.' + r['output']: r for r in rows if r['cls'] != 'skip'}
    out = []
    for r in rows:
        if r['family'] != 'moment':
            continue
        node, story = r['node'], moments.STORY.get('/'.join(r['name'].split('/')[-2:]))
        at = level.g.world(level.comps, [(None, i) for i in node[:-1]], node[-1])[3][:3]
        m = {'row': r, 'at': at, 'story': story is not None, 'told': [], 'seen': None, 'shuts': [], 'loud': []}
        if story:
            assert level.comps.title == story.level and r['output'] == story.output, r['name']
            m['told'] = [(named[name], ms) for name, ms in story.told]
            assert all(x['cls'] == 'Taken' and x['once'] and x['stepKeys'] for x, _ in m['told']), r['name']
            n, o = moments.by_name(level, story.seen)
            m['seen'] = level.pair(n), ids[o]
            for name, room in story.shuts:
                n, o = moments.by_name(level, name)
                doors = [t for t, _ in level.links(n, o)]
                assert doors and all(category(level, t, x)[0] == 'door' for t, x in level.links(n, o)), (name, 'does more than shut doors')
                m['shuts'].append((level.pair(n), ids[o], room))
            for name, left, room in story.loud:
                n, o = moments.by_name(level, name)
                links = [(holds.Holds.step_node(holds_of(level), t, r), x, f'{holds.last(level, r)}.{x}') for t, x in level.links(n, o) for r in [level.resolve(t)[0]]]
                assert set(left) <= {text_ for _, _, text_ in links}, (name, left, [text_ for _, _, text_ in links])
                m['loud'].append((level.pair(n), ids[o], room, [(level.pair(t), ids[x], False) for t, x, text_ in links if text_ not in left]))
        out.append(m)
    return out


def self_test(rows, found):
    """TECH_COMMS: the M07 beats."""
    by = {(r['name'].split('/')[-1], r['output'], r['name'].split('/')[-2]): r for r in rows}

    def cls(name, output, where='M07_Pt1'):
        return by[name, output, where]['cls']
    assert cls('FrontDesk_1', 'started') == 'Host' and cls('FrontDesk', 'started') == 'Host'            # steps 2, reception
    assert cls('TASK_Use_Console_Standing_High_1', 'task_finished') == 'Host'                           # step 13
    assert cls('CMD_GoTo_Behind_Door', 'succeeded') == 'Host'                                           # a collision barrier
    assert cls('Convo_1', 'started') == 'skip' and cls('CMD_Hughes_Move', 'start_applied') == 'skip'    # step 5: SCN1 starts the scene
    for name, output in (('CMD_GoTo_David', 'succeeded'), ('CMD_GoTo_Davey', 'succeeded'), ('CMD_Runaway_1', 'succeeded'), ('CMD_Die_3', 'killed')):
        assert cls(name, output) == 'skip', name                                                        # despawns, doors, jobs: channels
    keyboard = by['Use_Keyboard_1', 'used', 'Array_ControlRoom_Section_1']                              # step 12
    assert keyboard['cls'] == 'Shared' and keyboard['close'] == 'disable_use', keyboard
    for n in (1, 2, 3):                                                                                 # step 14
        game = by[f'Mini_games_{n}', 'on_success', 'InternalComms_Section_1']
        assert game['cls'] == 'Shared' and game['close'] == 'Disable_mini_games' and game['open'] == 'Enable_mini_games', game
    assert cls('Use_1', 'used', 'InternalComms_Section_1') == 'Shared' and cls('Use_3', 'used', 'Security_Checkpoint_Section_1') == 'Shared'
    tracker = by['Use_2', 'used', 'M07_Pt1']                                                            # the motion tracker pickup
    assert tracker['cls'] == 'Taken' and tracker['close'] == 'disable_use' and len(tracker['steps']) == 11 and not tracker['cuts'], tracker
    assert cls('Lift_logic_Large_1', 'Call_lift_bottom', 'Security_Checkpoint_Section_1') == 'Lift'     # step 8
    assert cls('Lift_logic_Large_1', 'Going_down', 'Security_Checkpoint_Section_1') == 'Lift'           # step 17
    assert cls('Lift_logic_Large_1', 'Going_up', 'Reception_Section_1') == 'skip'                       # step 21: the exit
    door = by['TerminalContent_1', 'selected', 'Reception_Section_1']
    assert door['cls'] == 'Shared' and len(door['cuts']) == 1, door                                     # StealCamera_Look_at_door
    relayed = [r for r in rows if r['cls'] != 'skip']
    assert not any('scene' in r['cats'] for r in relayed), [r['name'] for r in relayed if 'scene' in r['cats']]
    names = {p['name'].split('/')[-1] for p in found}
    assert {'LogicOnce_43', 'LogicOnce_20', 'LogicOnce_5', 'SetSubObjective_2_Another_way_in'} <= names, names


# What must come out for the devices that were not shared: (class, steps, counts once).
FOUND = {
    'BSP_TORRENS': {
        'Torrens_1/Use_2.used': ('Taken', None, False),                                                 # the med bed
        'M01_Pt01/USE_SignIn.used': ('Taken', 3, None),                                                 # the sign-in computer
        'M01_Pt01/KeyPadKeyCard_1.key_accepted': ('Shared', 0, True)},                                  # and its answer
    'HAB_SHOPPINGCENTRE': {
        'M14_Pt01/PreStartMissionSetup_1.LevelLoaded': ('Host', 0, False)},                             # the opening waits for Marlow and Waits to sit
    'HAB_AIRPORT': {
        'Entrance_Area_Section_1/TinyButton_1.Unlocked': ('Shared', 1, True),                           # the ramp to the ladder
        'Terminal_Section_1/Use_1.used': ('Shared', 0, None),                                           # the sweeper
        'M04_Pt01/CMD_GoTo_axel_walks_into_lift_2.succeeded': ('Host', 0, False),                       # the lift's panel is uncovered
        'M04_Pt01/CMD_GoTo_71.succeeded': ('Host', 0, False),
        'M04_Pt01/test_melee_attack.on_pressed_shoot': ('Shared', 0, True)},                                          # and the lower one
    # Heard inside a device, past its own outputs, and the Joe whose console makes the two levers live.
    'TECH_RND': {'Processing_Section_1/TASK_Use_Console_Standing_Standard_1.task_started': ('Host', 0, False)},
    'ENG_REACTORCORE': {'Cutting_VentDoor_1/UI_Icon_1.highlight': ('Shared', 0, True)},
    'SOLACE': {'ENVIRONMENT_Solace_1/_AmbulanceShuttle_Animated_1.Used': ('Exit', 0, False)},
    'SCI_HOSPITALLOWER': {'Emergency_Section_1/_AmbulanceShuttle_Animated_1.Finished': ('Exit', 0, False)},
}


def turns_test(level, ids):
    """second_turn.h names the entities of TURNS; they must be this level's."""
    import os
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'src', 'game', 'second_turn.h'), encoding='utf-8') as f:
        text = f.read()
    for path, cid in level.where.items():
        for e in level.comps[cid]['ents'].values():
            for done, (again, went) in TURNS.items():
                if e['variant'] != 'FUNCTION' or short_name(level, path + (e['id'],), done.rsplit('.', 1)[1]) != done:
                    continue
                words = []
                for name in (done.split('/')[1], again, went):
                    [(n, m)] = body_steps(level, path + (e['id'],), '', (name,))
                    words += ['0x%08Xu' % level.pair(n)[0], '0x%08Xu' % level.pair(n)[1], '0x%08Xu' % ids[m]]
                assert ', '.join(words) in text, ('second_turn.h', done, ', '.join(words))
                (box, shuts), up = PLACES[done]
                [(b, out)], [(t, m)], [(n, k)] = (body_steps(level, path + (e['id'],), '', (x,)) for x in (box, shuts, up))
                assert any((level.resolve(x)[0], y) == (level.resolve(t)[0], m) for x, y in level.links(b, out)), ('second_turn.h', box, 'does not lead to', shuts)
                words = ['0x%08Xu' % x for x in (*level.pair(b), *level.pair(n), ids[k])]
                assert ', '.join(words) in text, ('second_turn.h', box, ', '.join(words))


def clocks_test(level, ids):
    """death_clock.h names the entities of CLOCKS; they must be this level's, and what they set off a death."""
    import os
    with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'src', 'game', 'death_clock.h'), encoding='utf-8') as f:
        text = f.read()
    for path, cid in level.where.items():
        for e in level.comps[cid]['ents'].values():
            for clock in CLOCKS:
                node, output = path + (e['id'],), clock.rsplit('.', 1)[1]
                if e['variant'] != 'FUNCTION' or output not in level.outputs(node) or short_name(level, node, output) != clock:
                    continue
                words = ', '.join('0x%08Xu' % x for x in (*level.pair(node), ids[output]))
                assert words in text, ('death_clock.h', clock, words)
                hits = [level.resolve(t)[1] or {} for hs in walk(level, node, output).values() for t, _ in hs]
                assert any(h.get('type') == 'CMD_Die' or level.definition(h).endswith('Health_Damage_Death') for h in hits if h), ('death_clock.h', clock, 'kills nobody', sorted({str(h.get('name')) for h in hits}))
                if CLOCKS[clock]:
                    name, pin = CLOCKS[clock].rsplit('.', 1)
                    again = next(path + (x['id'],) for x in level.comps[cid]['ents'].values() if x['name'] == name and x['variant'] == 'FUNCTION')
                    assert again == node or any(level.resolve(t)[0] == node and m == 'trigger' for o in level.outputs(again) for t, m in level.links(again, o)), ('death_clock.h', clock, name, 'does not start it')
                    words = ', '.join('0x%08Xu' % x for x in (*level.pair(again), ids[pin]))
                    assert words in text, ('death_clock.h', clock, name, words)


def device_self_test(name, rows):
    """Every level: a DEVICES output is relayed wherever it is a pin, with its steps; FOUND's rows are there."""
    by = {'/'.join(r['name'].split('/')[-2:]) + '.' + r['output']: r for r in rows}
    for key, (cls, steps, once) in FOUND.get(name, {}).items():
        r = by[key]
        assert r['cls'] == cls and (len(r['steps']) == steps if steps is not None else r['steps']) and once in (None, r['once']), (key, r)
    cranks = [r for r in rows if r['output'] == 'complete' and len(r['steps']) == 9]
    assert len(cranks) == {'HAB_AIRPORT': 3, 'HAB_SHOPPINGCENTRE': 1, 'ENG_ALIEN_NEST': 1}.get(name, 0), (name, len(cranks))
    assert all(r['cls'] == 'Shared' and r['once'] and r['open'] == 'reset_use' and not r['close'] for r in cranks), cranks
    braces = [r for r in rows if r['output'] == 'unlocked' and len(r['steps']) == 12]
    assert len(braces) == {'HAB_AIRPORT': 4, 'TECH_HUB': 5, 'TECH_RND': 2, 'TECH_COMMS': 1, 'SCI_HUB': 1}.get(name, 0), (name, len(braces))
    assert all(r['cls'] == 'Shared' and r['once'] and not r['open'] for r in braces), braces
    # Fuse levers, hack boxes, vent covers and platforms: every one of them that has the pin.
    for output, want in (('level_is_pulled', {'ENG_REACTORCORE': 4, 'SCI_ANDROIDLAB': 10, 'SOLACE': 1, 'TECH_HUB': 3, 'TECH_RND': 2}),
                         ('on_exit_success', {'TECH_MUTHRCORE': 4}),
                         ('HackSucceeded', {'ENG_TOWPLATFORM': 2, 'SCI_ANDROIDLAB': 1, 'SCI_HOSPITALLOWER': 1, 'SOLACE': 1, 'TECH_HUB': 1,
                                            'TECH_MUTHRCORE': 4, 'TECH_RND_HZDLAB': 1}),
                         ('finish_cut', {'TECH_COMMS': 4, 'ENG_REACTORCORE': 1, 'SCI_HUB': 1, 'TECH_HUB': 1})):
        got = [r for r in rows if r['output'] == output and r['cls'] == 'Shared' and r['once']]
        assert len(got) == want.get(name, 0), (name, output, len(got))


def emit(levels, sources, reference):
    """src/game/beat_catalog.h."""
    out = ['#pragma once', '#include <cstdint>', '// Generated by tools/trigger-manifest/generate.py (beats.py) from each session level\'s CATHODE export:'] + \
        sources(levels) + [
            '// Do not edit. Story beats that no volume starts: outputs (entity script pair, output key) whose firing differs',
            '// between the two machines and whose script consequences have no channel of their own (src/game/beat_relay.cpp,',
            '// beat_policy.h; the rules: beats.py). Classes: Host (an NPC callback or a dice roll: the host\'s firing is relayed, the',
            '// client\'s own dropped), Shared (a device outcome: the client\'s own firing is asked of the host), Lift (a lift\'s',
            '// outputs: Host with [net] lift_relay, else Shared), Taken (a story pickup: native where it is used, its steps, script',
            '// methods (entity pair, method key) the other machine runs instead), Exit (the press that takes an exit: told to the host only, which runs',
            '// its steps). close/open: input pins that shut a used device on the',
            '// other machine, and that make it usable again; once: it counts one time until the open pin runs (always so with a close',
            '// pin). A Shared row with steps is a device whose own look and state the other machine is given (beats.py DEVICES). cuts: StealCamera',
            '// nodes the beat starts, kept to the machine of the player who caused it. Rows sorted by (leaf, key, parent); probes by (leaf, parent). The comment lines',
            '// after each table are the candidate beats that are not relayed, with the reason.',
            'namespace aimp::beat_catalog {',
            'enum class Class : uint8_t { Host = 1, Shared = 2, Lift = 3, Taken = 4, Exit = 5 };',
            'struct Pair { uint32_t leaf, parent; };',
            'struct Row { uint32_t leaf, parent, key; Class cls; uint32_t close, open; uint16_t cutFirst, cutCount; const char* name;',
            '             uint16_t stepFirst, stepCount; bool once; uint16_t holdFirst, holdCount; bool dice = false; };',
            '// fires: `method` is an output of the entity, not a pin of it.',
            'struct Step { uint32_t leaf, parent, method; bool fires; };',
            '// What the beat may not do to a player who did nothing (holds.py): the output `key` is dropped the next time it fires on that',
            '// machine and the steps run instead. always: whatever that player does; else not while it is in such a device itself. key 0: a scene',
            '// whose player is the one who caused the beat (scene_relay.cpp); key 1: a VariableThePlayer that says who holds that scene\'s props.',
            'struct Hold { uint32_t leaf, parent, key; uint16_t stepFirst, stepCount; bool always; };',
            '// A story volume that takes only the player who walked in.',
            'struct Alone { uint32_t leaf, parent, key; uint16_t holdFirst, holdCount; const char* name; };',
            '// The open pin of a device whose row is an output of a part of it: running it makes rows[row] possible again.',
            'struct Open { uint32_t leaf, parent, key; uint16_t row; };',
            '// A script latch (LogicOnce on_success) or objective (triggered) the relayed beats lead to, counted on each machine.',
            'struct Probe { uint32_t leaf, parent, key; const char* name; };',
            '// "A save was restored": outputs a friend who joins the host\'s running world must not fire (game/restored_scripts.h).',
            'struct Restored { uint32_t leaf, parent, key; };',
            '// An exit of the level (exits.py): the instance of its SwitchLevel, the row of its press (0xFFFF: a mission\'s end nobody presses), and the',
            '// last step of its script that ends a mission: entity and output sign, and what gives that step, an output (fires) or a pin of the same entity.',
            'struct Exit { uint32_t exit; uint16_t press; uint32_t leaf, parent, sign, rest; bool fires; const char* name; };',
            '// A scene that goes one way only (together.py): the other player is set down at (at) before rows[row] runs on its machine, unless it is in the',
            '// box (here); one who could not come is put at (late) once it is free, unless it is in the box (past); hasLate false: nothing shuts behind it.',
            '// Later nobody can get on from the box (behind). The scene plays in the box (there). In the order of the story. body: a scene of it takes the',
            '// body of the player (scene_tracks.json): it is played for both whatever [net] scene_together says. rideMs: it sets a platform off that is in the box',
            '// (here) then and moves for so long, sideways too (along); whoever stands on it is carried (together_policy.h Ride).',
            'struct Together { uint16_t row; float at[3], here[6]; bool hasLate; float late[3], past[6], behind[6], there[6]; uint16_t until; bool safe; bool body; uint16_t rideMs; bool along; };',
            '// What a box shows once (moments.py): rows[row] begins at once for whoever walks in, and over the link for the other player. story: however far',
            '// that one is; else only beside (at). told: what the walker\'s own scene says later, and after how long the host runs its steps itself (0xFFFF: none).',
            '// seen: the output that is the blast itself. shut: rows[row] shuts this room with (leaf, parent, key), unless one of the players is outside of it.',
            'struct Moment { uint16_t row; float at[3]; bool story; uint16_t told[2]; uint32_t toldMs[2]; uint32_t seenLeaf, seenParent, seenKey; };',
            'struct Shut { uint16_t row; uint32_t leaf, parent, key; float room[6]; };',
            '// loud: the output (leaf, parent, key) of rows[row] has steps that fill the whole picture or sound; for a partner outside of the room only these steps run.',
            'struct Loud { uint16_t row; uint32_t leaf, parent, key; float room[6]; uint16_t stepFirst, stepCount; };',
            '// An NPC\'s walk that starts itself again when it fails and whose arrival alone opens a step (beats.py stuck_walks).',
            'struct Walk { uint32_t leaf, parent, failed, succeeded; const char* name; };']
    for lv in levels:
        rows = [r for r in lv['beats'] if r['cls'] != 'skip']
        cuts, steps, opens, held, louds = [], [], [], [], []

        def hold(found):
            first = len(held)
            for h in found:
                held.append(f'    {{0x{h["pair"][0]:08X}u,0x{h["pair"][1]:08X}u,0x{h["key"]:08X}u,{len(steps)},{len(h["steps"])},{"true" if h["always"] else "false"}}},')
                steps.extend(h['steps'])
            return f'{first},{len(found)}'
        out.append(f'namespace gen_{lv["level"]} {{')
        lines = []
        for r in rows:
            first = len(cuts)
            cuts += r['cuts']
            step = len(steps)
            steps += r['stepKeys']
            if r['opener']:
                opens.append((r['opener'][0], r['opener'][1], r['openKey'], len(lines)))
            lines.append(f'    {{0x{r["leaf"]:08X}u,0x{r["parent"]:08X}u,0x{r["key"]:08X}u,Class::{r["cls"]},0x{r["closeKey"]:08X}u,0x{0 if r["opener"] else r["openKey"]:08X}u,'
                         f'{first},{len(r["cuts"])},"{text(r)}",{step},{len(r["stepKeys"])},{"true" if r["once"] else "false"},{hold(r["holds"])}{",true" if r["family"] == "random" else ""}}},   // {", ".join(r["cats"])}')
        out += table('Row', 'Rows', lines)
        alone = [f'    {{0x{a["pair"][0]:08X}u,0x{a["pair"][1]:08X}u,0x{a["key"]:08X}u,{hold(a["holds"])},"{clean(a["name"])}"}},' for a in lv['alone']]
        for m in lv['moments']:
            for p, k, room, found in m['loud']:
                louds.append((m['row'], p, k, room, len(steps), len(found)))
                steps.extend(found)
        out += table('Hold', 'Holds', held)
        out += table('Alone', 'Alones', alone)
        out += table('Pair', 'Cuts', [f'    {{0x{a:08X}u,0x{b:08X}u}},' for a, b in cuts])
        out += table('Step', 'Steps', [f'    {{0x{p[0]:08X}u,0x{p[1]:08X}u,0x{m:08X}u,{"true" if f else "false"}}},' for p, m, f in steps])
        out += table('Open', 'Opens', [f'    {{0x{a:08X}u,0x{b:08X}u,0x{k:08X}u,{i}}},' for a, b, k, i in sorted(opens)])
        out += table('Probe', 'Probes', [f'    {{0x{p["leaf"]:08X}u,0x{p["parent"]:08X}u,0x{p["key"]:08X}u,"{clean(p["name"])}"}},' for p in lv['probes']])
        out += table('Restored', 'Restores', [f'    {{0x{r["pair"][0]:08X}u,0x{r["pair"][1]:08X}u,0x{r["key"]:08X}u}},   // {clean(r["name"])}' for r in lv['restored'] if not r['kept']])
        kept = collections.Counter((clean(r['name']).split('/')[-1] if r['kept'].startswith('it only') else clean(r['name']), r['kept']) for r in lv['restored'] if r['kept'])
        out += [f'// fired by a joining friend too: {n} x {name}: {why}' for (name, why), n in sorted(kept.items())]
        out += table('Walk', 'Walks', [f'    {{0x{w["leaf"]:08X}u,0x{w["parent"]:08X}u,0x{w["failed"]:08X}u,0x{w["succeeded"]:08X}u,"{clean(w["name"])}"}},   // {", ".join(w["opens"])}'
                                       for w in lv['walks']])
        at = {((r['leaf'], r['parent']), r['key']): i for i, r in enumerate(rows)}
        out += table('Exit', 'Exits', [f'    {{0x{x["exit"]:08X}u,{at[x["press"]] if x["press"] else 0xFFFF},0x{x["pair"][0]:08X}u,0x{x["pair"][1]:08X}u,0x{x["sign"]:08X}u,0x{x["rest"]:08X}u,'
                                       f'{"true" if x["fires"] else "false"},"{clean(x["name"])}"}},' for x in sorted(lv['exits'], key=lambda x: x['exit'])])
        def floats(v):
            return '{' + ','.join(f'{x:g}f' if '.' in f'{x:g}' else f'{x:g}.f' for x in v) + '}'
        scenes = [(at[(r['leaf'], r['parent']), r['key']], together.SCENES[r['leaf'], r['parent']], r) for r in lv['together']]
        names = {(r['leaf'], r['parent'], r['output']): i for i, r in enumerate(rows)}

        def over(lv, r):                                     # the row after which `behind` is over
            return names.get(lv['over'].get((r['leaf'], r['parent'])), 0xFFFF)
        out += table('Together', 'Togethers', [f'    {{{i},{floats(s.at)},{floats(s.here)},{"true" if s.late else "false"},{floats(s.late or (0, 0, 0))},{floats(s.past or (0,) * 6)},{floats(s.behind or (0,) * 6)},{floats(s.there or s.here)},{over(lv, r)},{"true" if s.safe else "false"},{"true" if r["body"] else "false"},{s.ride[0]},{"true" if s.ride[1] else "false"}}},   // {s.name}' for i, s, r in sorted(scenes, key=lambda x: list(together.SCENES.values()).index(x[1]))])
        def number(r):
            return at[(r['leaf'], r['parent']), r['key']]
        shown, shuts = [], []
        for m in lv['moments']:
            assert len(m['told']) <= 2
            told = [(number(x), ms) for x, ms in m['told']] + [(0xFFFF, 0)] * (2 - len(m['told']))
            pair, key = m['seen'] or ((0, 0), 0)
            shown.append(f'    {{{number(m["row"])},{floats(m["at"])},{"true" if m["story"] else "false"},{{{told[0][0]},{told[1][0]}}},{{{told[0][1]},{told[1][1]}}},0x{pair[0]:08X}u,0x{pair[1]:08X}u,0x{key:08X}u}},   // {text(m["row"])}')
            shuts += [f'    {{{number(m["row"])},0x{p[0]:08X}u,0x{p[1]:08X}u,0x{k:08X}u,{floats(room)}}},' for p, k, room in m['shuts']]
        out += table('Moment', 'Moments', shown)
        out += table('Shut', 'Shuts', shuts)
        out += table('Loud', 'Louds', [f'    {{{number(r)},0x{p[0]:08X}u,0x{p[1]:08X}u,0x{k:08X}u,{floats(room)},{first},{n}}},' for r, p, k, room, first, n in louds])
        out += [f'// shown once, but each player for himself: {clean(name)}: {why.replace(chr(92), "/")}' for name, why in lv['kept']]
        for name, found in [(text(r), r['holds']) for r in rows] + [(clean(a['name']), a['holds']) for a in lv['alone']]:
            out += [f'// only for the player who did it: {name}: {h["text"].replace(chr(92), '/')}' for h in found if h['text']]
        out += [f'// takes both players: {text(r)}: {r["both"]}' for r in rows if r['both']]
        out += [f'// behind the first player: {x}' for x in lv['shuts']]
        out += [f'// not relayed: {text(r)}: {r["why"]}' for r in sorted(lv['beats'], key=lambda r: text(r)) if r['cls'] == 'skip']
        out.append('}')
    out.append('struct Table { const char* level; const char* archive; const Row* rows; unsigned count; const Pair* cuts; unsigned cutCount;')
    out.append('               const Probe* probes; unsigned probeCount; const Step* steps; unsigned stepCount;')
    out.append('               const Open* opens; unsigned openCount; const Restored* restored; unsigned restoredCount; const Walk* walks; unsigned walkCount;')
    out.append('               const Hold* holds; unsigned holdCount; const Alone* alones; unsigned aloneCount; const Exit* exits; unsigned exitCount;')
    out.append('               const Together* togethers; unsigned togetherCount; const Moment* moments; unsigned momentCount; const Shut* shuts; unsigned shutCount; const Loud* louds; unsigned loudCount; };')
    out.append('inline constexpr Table Tables[] = {')
    out += [f'    {{"{lv["level"]}","{lv["archive"]}",gen_{lv["level"]}::Rows,gen_{lv["level"]}::RowsCount,gen_{lv["level"]}::Cuts,'
            f'gen_{lv["level"]}::CutsCount,gen_{lv["level"]}::Probes,gen_{lv["level"]}::ProbesCount,'
            f'gen_{lv["level"]}::Steps,gen_{lv["level"]}::StepsCount,gen_{lv["level"]}::Opens,gen_{lv["level"]}::OpensCount,'
            f'gen_{lv["level"]}::Restores,gen_{lv["level"]}::RestoresCount,'
            f'gen_{lv["level"]}::Walks,gen_{lv["level"]}::WalksCount,'
            f'gen_{lv["level"]}::Holds,gen_{lv["level"]}::HoldsCount,gen_{lv["level"]}::Alones,gen_{lv["level"]}::AlonesCount,'
            f'gen_{lv["level"]}::Exits,gen_{lv["level"]}::ExitsCount,gen_{lv["level"]}::Togethers,gen_{lv["level"]}::TogethersCount,'
            f'gen_{lv["level"]}::Moments,gen_{lv["level"]}::MomentsCount,gen_{lv["level"]}::Shuts,gen_{lv["level"]}::ShutsCount,gen_{lv["level"]}::Louds,gen_{lv["level"]}::LoudsCount}},' for lv in levels]
    out += ['};', f'inline constexpr unsigned TableCount = {len(levels)};',
            f'inline constexpr unsigned Capacity = {max(sum(r["cls"] != "skip" for r in lv["beats"]) for lv in levels)};   // the largest row table',
            f'inline constexpr unsigned HoldCapacity = {max(len(r["holds"]) for lv in levels for r in lv["beats"] + lv["alone"])};   // the most of one beat',
            f'inline constexpr unsigned ExitCapacity = {max(len(lv["exits"]) for lv in levels)};',
            f'inline constexpr unsigned WalkCapacity = {max(1, max(len(lv["walks"]) for lv in levels))};',
            f'inline constexpr unsigned ProbeCapacity = {max(len(lv["probes"]) for lv in levels)};',
            f'static_assert(Tables[0].count && Tables[0].level[0] == \'{reference[0]}\');   // {reference} first (offline tests)',
            '}  // namespace aimp::beat_catalog', '']
    return '\n'.join(out)


def clean(name):
    return name.replace('\\', '/').replace('"', "'")[-70:]


def text(r):
    return clean(f'{r["name"]}.{r["output"]}')


def table(kind, name, lines):
    if not lines:
        return [f'inline constexpr const {kind}* {name} = nullptr;', f'inline constexpr unsigned {name}Count = 0;']
    return [f'inline constexpr {kind} {name}[] = {{'] + lines + ['};', f'inline constexpr unsigned {name}Count = {len(lines)};']
