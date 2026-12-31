"""Scenes that go one way only: whoever sets one off, the other player is brought along (src/game/together.h, [net] scene_together).

The way, begun with mission 2's fall: a scene may start when either player is there, and the other one is taken into it. These are
the volumes and prompts whose scene moves a player to a place the other cannot reach afterwards, or whose story waited for the host alone.
Each is a beat of class Shared that counts once and begins at once for whoever set it off, and its volume belongs to whoever walks in
(trigger class P: the partner's copy never drives it). On the machine of the player who did nothing the output waits until that player
stands at `at`; one who cannot come (dead, down, hiding, grabbed) is left out of the scene (holds.py) and set down at `late` as soon as it
is free, unless it is past the place already.

  at      the floor where the other player is set down before the scene runs for it
  here    the box in which it already belongs to the scene and is not moved
  late    where one who missed the scene is put, None: nothing shuts behind the scene
  past    the box in which it needs no such help
  behind  the box in front of what the scene shuts. Once the scene has been, nobody can get on from there, so whoever stands in it later (a friend who
          joins again, a player who was down: both are put on the nearest walkable floor, and a lift shaft has none) is set down at the
          late of the last scene of the level that has been
  there   the box the scene plays in, None: `here`. A partner outside of it has left the scene, and whoever stands beside it is not carried back
  until   the beat ('<parent>/<entity>.<output>', one that counts once) after which `behind` is nobody's concern any more: the way back is open again, or the story
          has gone on so far that this place may be visited anew
  safe    True: the scene only shuts a way, the ground in `there` stays as it is. A friend who joins after it is then left where it stands; else it is
          set down at `late` before the script runs, for that may take the floor away (together_policy.h InDanger)
  ride    (ms, True: it goes sideways too): the output sets a platform off that stands in `here` and moves for so long. The two games' platforms are never at the same place at the same moment,
          so the partner's body on it is left to its own platform meanwhile (together_policy.h Ride)
SCENES is in the order of the story. Boxes are (min x, y, z, max x, y, z) in the level."""
import collections

Scene = collections.namedtuple('Scene', 'level name output at here late past behind there until safe ride', defaults=(None, None, None, False, (0, False)))
OFFICE = (-25.0, -7.4, 16.6, -5.0, -3.5, 60.0)               # ... and the vent and the office before that iris
SHAFT = (-22.6, -25.5, 11.9, -16.3, -7.6, 17.1)              # ENG_TOWPLATFORM: the shaft of the falling lift, from the iris down
WALKWAY = (15.0, -6.0, -57.2, 45.0, 8.0, 0.0)                # ... the platform on top of the small lift and the way to the trolley, up to its gate
SCENES = {
    # The tunnels before it: a burning wall goes up a metre behind whoever sees the Alien there, and stays.
    (0x5801382D, 0x4178A7A1): Scene('ENG_TOWPLATFORM', 'M33_Pt01/TUNNEL_ALIEN_SCENE', 'on_entered', (-67.6, 2.85, 72.7), (-68.9, 0.5, 70.0, -62.0, 6.0, 76.0),
                                    (-66.0, 1.9, 72.3), (-68.9, -12.0, 10.0, 0.0, 12.0, 85.0), (-112.0, 0.0, 50.0, -69.4, 9.0, 100.0)),
    # The room that drops: its door shuts for good, and the floor goes with whoever is on it.
    (0xBF3CAC63, 0xE8E12781): Scene('ENG_TOWPLATFORM', 'Tunnels_Section_1/TRIGGER_ROOM_SHIFT', 'on_entered', (-43.9, 2.6, 67.8), (-49.0, -3.0, 58.0, -38.5, 5.0, 71.0),
                                    (-43.9, 2.6, 64.0), (-60.0, -12.0, 10.0, -5.0, 12.0, 71.0), (-49.0, 0.0, 74.9, -38.0, 6.0, 86.0)),
    # The last mission's falling lift: the iris shuts behind the first player for good and is the only way (the level's zones: ZoneLink_11).
    (0x920BE0DF, 0x59A677FF): Scene('ENG_TOWPLATFORM', 'Platform_Section_1/LandOnElevator', 'on_entered', (-19.6, -9.0, 14.9), SHAFT, (-19.6, -9.0, 14.9), SHAFT, OFFICE),
    # The ladder ends, the player falls and the lift comes down after it. late: where the story leaves both. At -18.4, 14.9 the egg
    # beside it (Good_Egg_1) opened in 3 of 5 runs of tow_lift_down, and never for who fell.
    (0x8BE526EF, 0x59A677FF): Scene('ENG_TOWPLATFORM', 'Platform_Section_1/FallOffLadder', 'on_entered', (-19.6, -23.9, 14.2), (-22.6, -25.5, 11.9, -16.3, -17.0, 17.1),
                                    (-19.6, -23.9, 14.4), SHAFT, OFFICE, SHAFT),
    # The climb out: the lift falls the rest of the way into the shaft.
    (0x976E18BE, 0x59A677FF): Scene('ENG_TOWPLATFORM', 'Platform_Section_1/Use_2', 'used', (-19.5, -23.9, 13.6), (-22.6, -25.5, 11.9, -16.3, -21.5, 17.1),
                                    (-19.5, -22.2, 9.8), (-60.0, -40.0, -200.0, 60.0, 40.0, 12.0), (-22.6, -25.5, 12.4, -16.3, -8.0, 17.1)),
    # The airlock of the finale, which shuts behind whoever is in it.
    (0x5D966298, 0x4178A7A1): Scene('ENG_TOWPLATFORM', 'M33_Pt01/InAirlock', 'on_entered', (22.98, -21.2, -4.0), (21.0, -23.0, -5.8, 25.0, -18.0, -3.1),
                                    (22.98, -21.2, -4.0), (15.0, -60.0, -200.0, 200.0, 60.0, -3.1), (15.0, -23.0, -2.4, 31.0, -17.0, 4.0)),
    # The small lift behind that airlock goes up once: its button is in the car and has no power any more at the top. behind: from the airlock to the car, not the car.
    (0x3A2CBB9D, 0x68788F96): Scene('ENG_TOWPLATFORM', 'Small_Engineering_Lift_1/TinyButton_2', 'button_is_pushed', (24.9, -20.75, -10.7), (23.0, -22.5, -13.0, 27.2, -14.0, -9.1),
                                    (25.0, -1.7, -14.9), (-200.0, -6.0, -200.0, 60.0, 40.0, 0.0), (15.0, -24.0, -9.0, 31.0, -17.0, 4.0), (23.0, -22.5, -13.0, 27.2, 1.0, -9.1),
                                    ride=(19500, False)),
    # The trolley to the clamps: one ride, no way back, and its press stops the 90 s clock that burns whoever has not pressed (DeathTimer).
    # Interacted comes a second before the lever's Unlocked, and that one second before it moves: time to be set down on it.
    (0x66D3DCB1, 0x0CC512BD): Scene('ENG_TOWPLATFORM', 'Trolley/Wall_Control_Package_1', 'Interacted', (31.8, 1.05, -58.6), (29.5, -1.0, -61.0, 32.9, 4.0, -57.7),
                                    (-66.6, 1.05, -115.3), (-140.0, -5.0, -170.0, -64.5, 40.0, -90.0), WALKWAY, (-64.5, -3.0, -118.0, 36.0, 6.0, -56.4), ride=(22800, True)),
    # The last scene of the campaign, behind the next door, takes both from wherever they are: a friend at the other end of the ship played it in a place its game had not loaded, the
    # Alien and its own hands before a black picture (twin end_client_away). The box before that door lets the Alien in; the door's button is six metres on.
    (0xC54A78BC, 0xC50AA89B): Scene('BSP_TORRENS', 'M34_Pt01_1/PTB_AlienSpawn', 'on_entered', (17.0, 7.62, -1.6), (13.9, 6.5, -6.5, 21.4, 10.5, 2.9), None, None),
    # The lift that falls past the ladder, and the ladder with it.
    (0x2CFB242B, 0x30B2F915): Scene('SCI_ANDROIDLAB', 'M21_Pt01/PlayerTriggerBox_lift_fall_crossing', 'on_entered', (-42.35, 14.3, 67.0),
                                    (-46.0, 11.0, 63.0, -38.0, 17.0, 70.0), (-42.3, 14.9, 65.78), (-60.0, 13.0, 40.0, -20.0, 40.0, 66.2), (-47.0, 10.0, 67.6, -36.0, 16.0, 75.0)),
    # The Alien's last attack in the reception: a door shuts, and only the end of the scene opens the way up.
    (0xF2B0BF48, 0x6D42B763): Scene('SCI_HOSPITALLOWER', 'M10_E3/[M10]_EscapeSequence_3', 'on_entered', (51.1, 0.5, -44.4), (50.2, -1.0, -48.0, 60.0, 4.0, -41.0),
                                    (52.4, 0.5, -45.0), (50.2, -1.0, -60.0, 100.0, 30.0, -30.0), (44.0, -1.0, -50.0, 49.9, 4.0, -40.0)),
    # Film 12 and the next objective.
    (0x4F953021, 0x5F472BEB): Scene('HAB_AIRPORT', 'M04_Pt01/PlayerTriggerBox_start_cs12', 'on_entered', (19.9, 3.55, 20.7), (13.0, 2.5, 14.0, 27.0, 7.0, 28.0), None, None),
}


# Missions 8 to 13. Inside a level the order is the story's. Every spot is a floor measured in a game (trap_floors_*) and
# lies at least 5 m from any fire and any vent the Alien reaches out of: the first ones of the lab lay under two of them, the one before the showroom beside a gas leak.
LAB = (-30.0, 10.0, -70.0, 30.0, 21.0, -4.9)                 # TECH_RND_HZDLAB: the ejectable lab and the decontamination corridor, from Door_SML_HAB_B_1 on; the offices lie above y 23
SHOWROOM_OUT = (-39.7, 10.0, -60.0, 60.0, 30.0, 60.0)      # SCI_ANDROIDLAB: the floor before the showroom
SAMUELS = (64.0, 2.0, 13.2, 95.0, 12.0, 60.0)              # ... and the rooms behind the door to Samuels
SCENES.update({
    # Mission 10, the Alien's trap: the power lever of the lab shuts the only door to it, for good. Hack, Alien and the run belong to both.
    (0x313C4F1D, 0x27993FE0): Scene('TECH_RND_HZDLAB', 'Manual_B_2/Wall_Control_Package_1', 'Unlocked', (6.12, 16.1, -23.41), LAB, (6.12, 16.1, -23.41), LAB, (-60.0, 21.5, -60.0, 60.0, 45.0, 60.0), safe=True),
    # Mission 11: the Marshals' door and the floor vent shut behind whoever leaves, and three Joes come to the galleria.
    (0xFD5BBC85, 0x5800B99D): Scene('HAB_SHOPPINGCENTRE', 'M16_Part_02_1/[M16]MHQ_LOCKDOWN', 'on_entered', (12.5, 17.1, 33.0), (-300.0, -50.0, -300.0, 300.0, 80.0, 43.4),
                                    (12.5, 17.1, 33.0), (-300.0, -50.0, -300.0, 300.0, 80.0, 43.4), (-6.0, 14.0, 44.3, 30.0, 23.0, 80.0), None,
                                    'Shopping_Center_1/Wall_Generator01.complete', True),
    # Mission 9: an invisible wall seven metres behind the first one in the derelict, until the winch.
    (0xC51CAE9F, 0x8B8544DC): Scene('BSP_LV426_PT02', 'M13_Pt02/PTB_InsideDerelict', 'on_entered', (-66.4, 2.5, 75.5), (-300.0, -100.0, -300.0, 300.0, 100.0, 82.5), (-66.4, 2.5, 75.5),
                                    (-300.0, -100.0, -300.0, 300.0, 100.0, 82.5), (-300.0, -100.0, 83.3, 300.0, 100.0, 400.0), safe=True),
    # Mission 8: the lift to the transit control room goes down and stays off until the main console has been worked.
    (0xC2BAD4D8, 0x2FB7CD5F): Scene('SCI_HUB', 'M12_Pt01/Trigger_EnterControlRoom', 'on_entered', (32.25, 9.6, 65.9), (20.0, 6.5, 45.0, 60.0, 16.0, 95.0), (32.25, 9.6, 65.9),
                                    (20.0, 6.5, 45.0, 60.0, 16.0, 95.0), (-300.0, -50.0, -300.0, 300.0, 4.0, 300.0), None, 'M12_Pt01/Use_Keyboard_TransitMainConsole.AnimFinished', True),
    # Mission 12, the showroom: either button locks up to eight Joes in. Whoever is still inside is taken out; the door opens again later.
    (0x51636CED, 0xBF691DEE): Scene('SCI_ANDROIDLAB', 'ENVIRONMENT_AndroidLab_2/TinyButton_1', 'button_is_pushed', (-31.04, 18.5, 12.16), SHOWROOM_OUT, None, None),
    (0x9030A4B6, 0xBF691DEE): Scene('SCI_ANDROIDLAB', 'ENVIRONMENT_AndroidLab_2/TinyButton_2', 'button_is_pushed', (-31.04, 18.5, 12.16), SHOWROOM_OUT, None, None),
    # Samuels's room: the door shuts for two to four minutes, five levers and a countdown are inside. It opens again with Ricardo's briefing.
    (0xA02F48C2, 0x30B2F915): Scene('SCI_ANDROIDLAB', 'M21_Pt01/PlayerTriggerBox_13', 'on_entered', (73.0, 7.3, 18.5), SAMUELS, None, None),
    # Whichever comes first shuts it: that box, or the first look at the machine from a box around it. By the look the other one was shut out until 0.10.37.
    (0xF4352133, 0x30B2F915): Scene('SCI_ANDROIDLAB', 'M21_Pt01/TriggerCameraViewCone_14', 'enter', (73.0, 7.3, 18.5), SAMUELS, None, None),
})


# Ways that shut for good and are left as they are (locks.py), each with its reason: 'LEVEL:<source>.<output>><parent>/<thing>.<method>'.
OPEN = 'OPEN: nobody brings the second player along yet, and nothing for it has been played'
SHUTS = {
    'HAB_AIRPORT:M04_Pt01/PlayerTriggerBox_10.on_entered>M04_Pt01/invis_wall.enable': OPEN,

    'ENG_TOWPLATFORM:Platform_Section_1/MAINTENANCE RIG.selected>Platform_Section_1/Door_MED_5.request_close':
        'only closed, not locked: it opens to whoever walks up to it',
    'SCI_HUB:M09_Pt01/PlayerTriggerBox_6.on_entered>Hub_Section_1/Door_MED_SCI_3.force_close': 'the lift lobby: its lift is a level exit and takes both players',
    'ENG_TOWPLATFORM:Platform_Section_1/SuitCupboard_1.used>Platform_Section_1/Door_SML_1.force_close':
        'the suit swap sets the host at the locker and the friend beside it (player_swap.h); concluded, not played in this level',
    'ENG_TOWPLATFORM:SuitCupboard_1/UI_Icon_1.start>Platform_Section_1/Door_SML_1.force_close':
        'the suit swap sets the host at the locker and the friend beside it (player_swap.h); concluded, not played in this level',
    'HAB_SHOPPINGCENTRE:MHQ_Upper_1/Wall_Control_Package_4.Unlocked>M12_Pt03/CollisionBarrier_1.enable': 'Marlow talks and the level changes: it takes the one outside along',
    'HAB_SHOPPINGCENTRE:MHQ_Upper_1/Wall_Control_Package_4.Unlocked>M12_Pt03/CollisionBarrier_ForMarlowTalk.enable': 'Marlow talks and the level changes: it takes the one outside along',
    'TECH_MUTHRCORE:ENVIRONMENT_MuthrCore_1/Hacking_Standalone_3.HackSucceededExited>Central_Section_1/Iris_1.lock_door': 'film 29 puts both players in the core (its box is class S)',
    'TECH_MUTHRCORE:ENVIRONMENT_MuthrCore_1/Hacking_Standalone_3.HackSucceededExited>Central_Section_1/Iris_5.lock_door': 'film 29 puts both players in the core (its box is class S)',
    'TECH_RND_HZDLAB:Ejectable_1/Wall_Control_Package_2.Unlocked>Ejectable_1/Airlock_Int_3.force_close': 'the far airlock, and the level is over 20 s later for both',
}


def of(level_pairs):
    """{pair: Scene} of the scenes whose entity is in this level."""
    return {p: s for p, s in SCENES.items() if p in level_pairs}


def check(names):
    """names: {pair: 'parent/entity'} of the level."""
    for pair, name in names.items():
        assert SCENES[pair].name == name, (SCENES[pair].name, name)
