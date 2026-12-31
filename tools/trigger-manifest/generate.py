"""Offline per-level manifest of volume triggers, story gates and lifts for the host-authoritative policies.

One table per session level (tools/level-manifest/policy.json `session`), selected at runtime for the
active level (src/game/level_scripts.h). TECH_COMMS reads the CATHODE export of the retail COMMANDS.PAK
(SHA256 42fd34d7..., the same authored ids as the append-only Taylor package); every other session level
reads the export tools/level-manifest/run_all.ps1 writes from its installed archive (LevelManifest
--entities: build/entities/<LEVEL>.jsonl, the same record shape, with a meta line naming the archive digest
and the root composite). Writes src/game/trigger_catalog.h: per level, every PlayerTriggerBox,
PlayerUseTriggerBox and Box instance reachable from the level root, keyed by the
script pair that 530640 receives as the volume (entity leaf, instance hash of its parents:
CathodeLib ShortGuid.InstanceGuid / retail 4BF3D0 combine, tools/npc_path_binding.py).

Classes (src/game/trigger_policy.h):
  native no rule: unchanged retail behaviour on both machines (the default)
  P       presentation per player: the copy's events are dropped on both machines
  H       world with its own authoritative channel: host native for both players, client drops all
  S       story state: host native for both players and relayed (TRG1); client drops native, replays
  SP      story acting on VariableThePlayer: host-led (copy dropped on the host), client replays
          with its own player as subject
  N       NPC filters: host native, client drops all
  SE      SP whose story gate reads VariableThePlayer through story_gate_catalog.h: either player
          starts it on the host (the gate answers the nearer player), relayed; client replays with
          its own player ([ownership] story_gate_copy; off: SP)
  L       a lift car's rider volume (Large_Lift/In_lift of every Lift_logic_Large, Internal_Lift/In_lift of every Lift_logic): the host passes
          the copy's events too, so its lift counts and carries the copy, and src/game/lift_rides.cpp
          reads who rides from them; the client keeps P ([net] lift_relay; off: P)
  SS      SP that gates a host scene (scene_catalog.h, relayed): either player may lead the scene, so the
          host passes the copy too and relays it as S ([net] scene_relay; off: SP)
  B       S that only shuts the way behind a player: the host lets it fire when both have come through (volumes.py shuts_behind)
The M07_Pt1 rows are the reviewed by hand and, with ENVIRONMENT_Comms and the
Security_Checkpoint_Section lights, apply to TECH_COMMS only; the ENVIRONMENT archetypes (section 2.3:
terminals, lifts, vents, ...) apply in every level, as do the lift cars (L). The volumes of another level's own
scripts (missions, sections) are classed by what they lead to (volumes.py); other archetypes' stay native.

It also writes src/game/lift_catalog.h: every Lift_logic_Large instance (two cars, Bottom_Floor and
Top Floor, each a Large_Lift whose in-car LiftNumbers panel moves "the player" with
ApplyRelativeTransform from its own PositionMarker_2 to the other car's), with the script pairs the
lift relay resolves (car volume, panel and call icons, the VariableThePlayer entities the lift binds)
and the world geometry composed from the export (alias overrides included): the In_lift box and the
rider marker of each car, hence the ride's translation (src/game/lift_rides.h, LFT1).

It also writes src/game/story_gate_catalog.h: the M07_Pt1 VariableThePlayer entities that feed a
story gate (distance check, Convo membership, CMD_Idle facing), keyed by their script pair, each
with the NPC(s) whose nearer player the host answers (src/game/story_gates.cpp). Other levels have no reviewed gate (empty tables).

And src/game/beat_catalog.h: the story beats that no volume starts (NPC callbacks, device outcomes, lift outputs),
classified by rule in beats.py (src/game/beat_relay.cpp, [net] beat_relay).

And src/game/device_catalog.h: every use point of every level with what carries it (devices.py). A device that is neither shared
nor left out with a written reason ends the generation, --check included.

  python tools/trigger-manifest/generate.py [--check] [--jobs N] [--exports DIR]
"""
import argparse
import collections
import hashlib
import json
import math
import os
import sys

import beats
import bodies
import devices
import locks
import volumes
import ways

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
EXPORT = r'C:\alien-company\work\script-surface\baseline\tech-comms-entities.jsonl'
EXPORT_ARCHIVE = '42fd34d7faf7ea9a22b961d7c6a0c12700fa90327ca1f796f445cc958ecbdd3a'   # the baseline export's COMMANDS.PAK
EXPORTS = os.path.join(REPO, 'tools', 'level-manifest', 'build', 'entities')        # run_all.ps1 (LevelManifest --entities)
POLICY = os.path.join(REPO, 'tools', 'level-manifest', 'policy.json')
OUT = os.path.join(REPO, 'src', 'game', 'trigger_catalog.h')
GATE_OUT = os.path.join(REPO, 'src', 'game', 'story_gate_catalog.h')
LIFT_OUT = os.path.join(REPO, 'src', 'game', 'lift_catalog.h')
LEVELS_DIR = os.path.join(REPO, 'src', 'game', 'levels')
LEVEL_MANIFEST = os.path.join(LEVELS_DIR, 'TECH_COMMS.inc')
REFERENCE = 'TECH_COMMS'       # the reviewed level (M07 hand review, self tests); also the compile-time default
ROOT_COMPOSITE = '152EA5B6'    # TECH_Comms
ROOT_INSTANCE = 0x4AF05BFE     # ShortGuid.InstanceGuid
M07 = 'EE20B383'               # SCRIPT_StoryMission\M07_Inside_Comms\M07_Part_01\M07_Pt1
VOLUMES = {'PlayerTriggerBox': 1, 'PlayerUseTriggerBox': 2, 'Box': 3}
CLASSES = ('native', 'P', 'H', 'S', 'SP', 'N', 'SE', 'L', 'SS', 'B')
SCENE_OUT = os.path.join(REPO, 'src', 'game', 'scene_catalog.h')
BEAT_OUT = os.path.join(REPO, 'src', 'game', 'beat_catalog.h')
MOVIE_OUT = os.path.join(REPO, 'src', 'game', 'movie_catalog.h')
WAY_OUT = os.path.join(REPO, 'src', 'game', 'way_catalog.h')
DEVICE_OUT = os.path.join(REPO, 'src', 'game', 'device_catalog.h')
LIFT_LOGIC = '8611ADA1'        # Archetypes\Misc_Subarchetypes\Lift_logic_Large
LARGE_LIFT = 'Large_Lift'      # Archetypes\Animated_Geo\Lifts\Large_Lift (one car)
SMALL_LOGIC = 'B19F6616'       # Archetypes\Misc_Subarchetypes\Lift_logic: the same lift with a small car
SMALL_LIFT = 'Internal_Lift'   # its car


def combine(a, b):
    """CathodeLib ShortGuid.Combine / retail 4BF3D0."""
    if not b:
        return a
    if not a:
        return b
    mask = (1 << 64) - 1
    v = a | (b << 32)
    v = (~v + v * 262144) & mask
    v = ((v ^ (v >> 31)) * 21) & mask
    v = ((v ^ (v >> 11)) * 65) & mask
    return ((v >> 22) ^ v) & 0xffffffff


def parent_hash(parents):
    """Instance hash of an entity whose enclosing instance path (below the root) is `parents`."""
    v = parents[-1] if parents else 0
    for p in list(reversed(parents[:-1])) + [ROOT_INSTANCE]:
        v = combine(p, v)
    return v


# --- M07_Pt1 hand review -------------------------------------------
M07_CLASS = {}
for _name in ('MotionTracker_Tut', 'Trigger_Objective', 'Trigger_Verlaine', 'PlayerTriggerBox_10', 'Trigger_Open_Downstairs',
              'Trigger_Android_to_turn_off_Samuels', 'PlayerTriggerLoadMotionTracker', 'Trigger_LoadInM07Scene1',
              'PlayerTriggerBox_5', 'Trigger_Allow_Mission_Complete', 'Trigger_Turn_on_CCTV_Camera',
              'Trigger_TurnOffCamera_upstairs', 'PlayerTriggerBox_SGM_3011', 'PlayerTriggerBox_SGM_8235',
              'PlayerTriggerBox_SGM_9974', 'PlayerTriggerBox_21', 'PlayerTriggerBox_FinalCheckpoint', 'TriggerBox_Tutorial',
              'Trigger_Change_VDUS'):
    M07_CLASS[_name] = 'S'
for _name in ('Trigger_Spawn_AandH', 'Trigger_Start_Benson_fight', 'Trigger_Spawn_Upstairs_Droids', 'Trigger_RespawnDownstairs',
              'Trigger_Corridor_1_start', 'Trigger_Corridor_2_start', 'Trigger_Array_2_start', 'Trigger_Droid_Through_Door',
              'Trigger_droid_through_door_no_see', 'PlayerTriggerAndroidSpeech', 'Trigger_Killer_droid_return',
              'Trigger_Unlocks_Comms_Door', 'Monitor1VDUs', 'Monitor2VDUs', 'PlayerTriggerBox_TurnOnVDUs1',
              'PlayerTriggerBox_TurnOnVDUs2', 'PlayerTriggerBox_9', 'Trigger_Enable_VDUJobs', 'Trigger_Enable_VDUJobs_2',
              'Trigger_TurnOffVDUs', 'PlayerTriggerBox_EnableStartOtherJobs', 'PlayerTriggerBox_StarOtherJobs',
              'PlayerTriggerBox_StarOtherJobs_2', 'PlayerTriggerBox_Disable_gotoDefault', 'Trigger_Corridor_droid_change',
              'Trigger_Corridor_droid_change_back', 'PlayerTriggerBackOut'):
    M07_CLASS[_name] = 'H'
# The reception's and the corridor's talks (Convo, Speech): no step takes a body, whoever comes first starts them (SE); a talk ends when both have walked
# on (B). Host-led SP for a while: the friend alone stood before a Joe that said nothing.
for _name in ('Trigger_No_Entry_to_internal_comms', 'Trigger_RIP_0100'):
    M07_CLASS[_name] = 'SE'
for _name in ('Trigger_Stop_Front_desk_convo', 'Trigger_Stop_Corridor_convo'):
    M07_CLASS[_name] = 'B'
# The Hughes scene's gate (M07_Scene01, scene_catalog.h): it enables Trigger_Start_Benson_fight (H) and starts
# the killer droid's line. As SP only the host's own player could lead the scene; with [net] scene_relay either
# player does (S), and the scene itself reaches both machines through SCN1 (src/game/scene_relay.cpp).
M07_CLASS['Trigger_AandHSpawn'] = 'SS'
# The two conversation Thinkers whose gate (PositionDistance to VariableThePlayer <= 3 m) the host
# evaluates with the nearer player (GATES below): either player may start them. Their stop boxes wait
# for both (B), so the first player to walk away never cuts the other's conversation; the distance
# gate pauses it.
for _name in ('Trigger_Front_desk_convo', 'Trigger_Corridor_convo'):
    M07_CLASS[_name] = 'SE'
for _name in ('Arrived At Bottom', 'Arrived At Top', 'Audio_ShuttleAreaMixing', 'PlayerTriggerBox_7', 'Trigger_Staircase_Music',
              'Trigger_Stop_adverts', 'Trigger_Motion_tracker_pickup', 'PlayerTriggerBox_2'):
    M07_CLASS[_name] = 'P'

# --- ENVIRONMENT archetypes, by the composite that defines the volume --
ARCHETYPE_CLASS = {}
for _name in ('Terminal_Interaction', 'Rewire', 'LiftNumbers', 'Large_Lift', 'Internal_Lift', 'Cutting_VentDoor', 'Mini_games',
              'Dial_system', 'SuitCupboard', 'Use_Keyboard', 'Door_Sml_Low_Vent', 'Door_Mechanism', 'CeilingDrop_Science', 'Iris',
              'Console', 'VendMachine_Drink', 'VendMachine_Tobacco', 'VendMachine_Hotfood', 'Transit_Barrier',
              'Tech_CommsExteriorVFX', 'Boombox', 'TECH_Comms_State1_VFX', 'TECH_Comms_State2_VFX', 'vent_y075',
              'Door_floor_vent_logic', 'Traversal_OneShot_OnSpline', 'Save_Terminal'):
    ARCHETYPE_CLASS[_name] = 'P'
# Health_Damage_Death holds no box (what a player sees of a wound). A Fire_Volume asks "is this a player" (FilterIsAPlayer) and then burns THE player of
# the machine (VariableThePlayer in shared_fire_2), not who stands in it: where the copy has a script identity (TECH_COMMS, HAB_SHOPPINGCENTRE) one player
# in the fire burnt both to death, in both games (fire_probe_client, _host).
ARCHETYPE_CLASS['Fire_Volume'] = 'P'
for _name in ('VentTraversalMarker', 'VentTraversalMarker6M'):
    ARCHETYPE_CLASS[_name] = 'H'
ARCHETYPE_CLASS['Security_Checkpoint_Section'] = 'S'   # checkpoint lights (world props)


class Script(dict):
    """composite id hex -> {'name', 'ents'}; `root` the level's root composite (EntryPoints[0]), `meta` the
    export's meta line (LevelManifest --entities; None for the TECH_COMMS baseline export)."""
    root = ROOT_COMPOSITE
    meta = None


def load(path):
    comps = Script()
    with open(path, encoding='utf-8') as f:
        for line in f:
            r = json.loads(line)
            if 'meta' in r:
                comps.meta = r['meta']
                comps.root = r['meta']['root']['hex']
                continue
            c = r['composite']
            comp = comps.setdefault(c['id']['hex'], {'name': c['name'], 'ents': {}})
            e = r['entity']
            comp['ents'][e['id']['hex']] = {
                'id': e['id']['hex'], 'name': e['name'], 'variant': e['variant'], 'type': e['type'],
                'func': e['function']['hex'] if e.get('function') else None,
                'links': [(l['sourceParameter']['label'], l['targetEntity']['hex'], l['targetParameter']['label'])
                          for l in (e.get('links') or [])],
                # output label -> its ShortGuid (the key 4BE0D0 fires; scene_catalog.h camera outputs)
                'outids': {l['sourceParameter']['label']: l['sourceParameter']['uint32'] for l in (e.get('links') or [])},
                'inids': {l['targetParameter']['label']: l['targetParameter']['uint32'] for l in (e.get('links') or [])},
                'params': {p['id']['label']: (p['dataType'], p['value']) for p in (e.get('parameters') or [])},
                'alias': tuple(x['hex'] for x in (e.get('aliasPath') or []) if x['uint32']),
                # a PROXY's target path from the level root (its first id is the root composite; beats.py)
                'proxy': tuple(x['hex'] for x in (e.get('proxyPath') or [])[1:] if x['uint32']),
            }
    return comps


def short(name):
    return name.split('\\')[-1]


def instance_paths(comps):
    """composite id -> list of instance paths [(entity name, entity id hex)] from the root."""
    paths = collections.defaultdict(list)

    def walk(cid, path, stack):
        paths[cid].append(path)
        if len(path) > 40:
            raise RuntimeError('composite hierarchy too deep')
        for e in comps[cid]['ents'].values():
            child = e['func']
            if e['variant'] == 'FUNCTION' and child in comps and child not in stack:
                walk(child, path + [(e['name'], e['id'])], stack | {child})
    walk(comps.root, [], {comps.root})
    return paths


def env_top_class(comp, e):
    """Top-level ENVIRONMENT_Comms boxes: map reveal (P), zone streaming (S), NPC flags (H)."""
    if e['name'].startswith('PlayerTriggerMap'):
        return 'P'
    targets = [comp['ents'].get(t) for _, t, _ in e['links']]
    types = {t['type'] for t in targets if t}
    if types & {'Zone', 'ZoneLink'}:
        return 'S'
    if 'NPC_set_behaviour_tree_flags' in types:
        return 'H'
    if types and types <= {'SoundObject', 'Sound', 'SoundPlaybackBaseClass'}:
        return 'P'
    return 'native'


def paired(comp, e):
    """Any exit output: PTB/PUTB on_exited, or a Box feeding a TriggerVolumeFilter with on_event_exited."""
    if any(sp == 'on_exited' for sp, _, _ in e['links']):
        return True
    if e['type'] == 'Box':
        for sp, t, tp in e['links']:
            te = comp['ents'].get(t)
            if te and te['type'] == 'TriggerVolumeFilter' and any(s == 'on_event_exited' for s, _, _ in te['links']):
                return True
    return False


def classify(cid, comp, e, path, reference=True):
    """reference: the level the hand review covers (TECH_COMMS); elsewhere only the archetype classes apply."""
    name = short(comp['name'])
    if not reference and (cid == M07 or name in ('ENVIRONMENT_Comms', 'Security_Checkpoint_Section')):
        return 'native'
    if cid == M07:
        if e['type'] == 'Box':
            return 'N'    # every M07 Box feeds an NPC/Android TriggerVolumeFilter
        return M07_CLASS.get(e['name'], 'native')
    if name == 'ENVIRONMENT_Comms':
        return env_top_class(comp, e)
    if name == 'Security_Checkpoint_Section' and e['type'] != 'PlayerTriggerBox':
        return 'native'   # its Boxes feed aliased section volumes, not the checkpoint lights
    if name in (LARGE_LIFT, SMALL_LIFT) and e['name'] == 'In_lift' and e['type'] == 'Box':
        return 'L'        # the car's rider volume (lift_catalog.h)
    return ARCHETYPE_CLASS.get(name, 'native')


def build(comps, reference=True):
    paths = instance_paths(comps)
    rows, seen = [], {}
    for cid, comp in comps.items():
        for e in comp['ents'].values():
            if e['type'] not in VOLUMES or cid not in paths:
                continue
            for path in paths[cid]:
                parents = [int(p[1], 16) for p in path]
                pair = (int(e['id'], 16), parent_hash(parents))
                labels = [p[0] for p in path][-2:] + [e['name']]
                row = {'leaf': pair[0], 'parent': pair[1], 'kind': VOLUMES[e['type']], 'type': e['type'],
                       'cls': classify(cid, comp, e, path, reference), 'paired': paired(comp, e),
                       'name': ('/'.join(labels) if len('/'.join(labels)) <= 63 else '/'.join(labels[-2:]))[-63:], 'composite': short(comp['name'])}
                if pair in seen:
                    raise RuntimeError(f'duplicate volume pair {pair[0]:08X}:{pair[1]:08X}: {seen[pair]["name"]} / {row["name"]}')
                seen[pair] = row
                rows.append(row)
    rows.sort(key=lambda r: (r['leaf'], r['parent']))
    return rows


# --- Story gates on VariableThePlayer  -------------------------------
# consumer entity in M07_Pt1, its pin onto the VariableThePlayer, the NPC instance(s) whose nearer
# player the host answers, and the pin through which the consumer reaches that NPC (graph check).
# Left out on purpose: VariableThePlayer_23 (every Ripley Speech line: per-machine voice),
# _11 (NoEntry Ripley line), _4 (shared with the M07_Scene01 player binds), _1 (Convo_1 starts the
# Hughes CAGE scene), _2 (NPC_Highest_Awareness_Monitor_3 -> Am_I_in_Combat gates the host's own
# StealCamera_3: the local camera's combat state is right as retail).
# What another mission asks about "the player" beside one NPC (the audit above is M07's alone): every VariableThePlayer of the mission's script
# that only these pins read, together with that NPC. HAB_AIRPORT: Axel waited for the host's player, whoever stood beside him.
NEARER = {'HAB_AIRPORT': (('M04_Pt01', 'AXEL'),)}
NEARER_PINS = {('PositionDistance', 'LHS'), ('PositionDistance', 'RHS'), ('Convo', 'members'), ('CMD_Idle', 'target_to_face')}

GATES = (
    ('PositionDistance_1', 'RHS', ('NPC_Front_desk_Droid',), 'LHS'),
    ('FrontDesk', 'members', ('NPC_Front_desk_Droid',), 'members'),
    ('PositionDistance_2', 'RHS', ('NPC_Corridor_droid',), 'LHS'),
    ('CMD_Idle_CorStopStop', 'target_to_face', ('NPC_Corridor_droid',), None),
    ('CMD_Idle_Chatting', 'target_to_face', ('NPC_Corridor_droid',), None),
    ('FrontDesk_1', 'members', ('NPC_Security_checkpoint_droid',), 'members'),
)


def manifest_characters(path=LEVEL_MANIFEST):
    """(leaf, parent) of every authored character in the generated TECH_COMMS level manifest."""
    import re
    text = open(path, encoding='utf-8').read()
    block = text[text.index('CharacterRef Characters[]'):]
    block = block[:block.index('};')]
    return {(int(a, 16), int(b, 16)) for a, b in re.findall(r'\{0x([0-9A-Fa-f]{8})u,0x([0-9A-Fa-f]{8})u,Species::', block)}


def build_gates(comps):
    paths = instance_paths(comps)
    m07 = comps[M07]
    assert len(paths[M07]) == 1, paths[M07]
    parents = [int(p[1], 16) for p in paths[M07][0]]
    by_name = collections.defaultdict(list)
    for e in m07['ents'].values():
        by_name[e['name']].append(e)
    incoming = collections.defaultdict(list)
    for e in m07['ents'].values():
        for sp, t, _ in e['links']:
            incoming[t].append((e['name'], sp))
    characters = manifest_characters()
    rows = []
    for consumer, pin, anchors, anchor_pin in GATES:
        (c,) = by_name[consumer]
        vtps = [m07['ents'][t] for sp, t, _ in c['links'] if sp == pin and t in m07['ents'] and m07['ents'][t]['type'] == 'VariableThePlayer']
        assert len(vtps) == 1, (consumer, vtps)
        vtp = vtps[0]
        # Only this consumer reads that VariableThePlayer entity: answering another player there
        # never reaches a bind, a Speech line or a teleport.
        assert incoming[vtp['id']] == [(consumer, pin)], (vtp['name'], incoming[vtp['id']])
        pairs = []
        for anchor in anchors:
            (a,) = by_name[anchor]
            assert comps.get(a['func'], {}).get('name', '').endswith('Android_NPC'), anchor
            if anchor_pin:
                assert any(sp == anchor_pin and t == a['id'] for sp, t, _ in c['links']), (consumer, anchor)
            else:   # a CMD_Idle reaches its NPC through the TriggerBindCharacter that applies it
                binds = [m07['ents'][s] for s in m07['ents'] if any(t == c['id'] for _, t, _ in m07['ents'][s]['links'])]
                assert any(b['type'] == 'TriggerBindCharacter' and any(sp == 'characters' and t == a['id'] for sp, t, _ in b['links'])
                           for b in binds), (consumer, anchor)
            # The Character sits in a composite the NPC archetype instances (test_trigger_policy.cpp's
            # corridor Joe path: .../NPC instance/1571CE30/B360341C): the manifest names exactly one.
            inner = [None] + [int(x['id'], 16) for x in comps[a['func']]['ents'].values()
                              if x['variant'] == 'FUNCTION' and x['func'] in comps]
            found = set()
            for i in inner:
                parent = parent_hash(parents + [int(a['id'], 16)] + ([i] if i is not None else []))
                found |= {(leaf, p) for leaf, p in characters if p == parent}
            assert len(found) == 1, (anchor, found)
            pairs.append(found.pop())
        rows.append({'leaf': int(vtp['id'], 16), 'parent': parent_hash(parents), 'anchors': pairs,
                     'name': f'M07_Pt1/{vtp["name"]} <- {consumer}.{pin}'})
    rows.sort(key=lambda r: (r['leaf'], r['parent']))
    assert len({(r['leaf'], r['parent']) for r in rows}) == len(rows)
    return rows


def build_nearer_gates(comps, level):
    """The rows of NEARER: one for each such VariableThePlayer, the NPC's Character its anchor."""
    paths, characters, rows = instance_paths(comps), manifest_characters(os.path.join(LEVELS_DIR, f'{level}.inc')), []
    for script, npc in NEARER.get(level, ()):
        (cid,) = [c for c in paths if short(comps[c]['name']) == script]
        (path,), ents = paths[cid], comps[cid]['ents']
        parents = [int(p[1], 16) for p in path]
        (anchor,) = [e for e in ents.values() if e['name'] == npc and e['func'] in comps]
        inner = [None] + [int(x['id'], 16) for x in comps[anchor['func']]['ents'].values() if x['variant'] == 'FUNCTION' and x['func'] in comps]
        found = {(leaf, p) for i in inner for leaf, p in characters if p == parent_hash(parents + [int(anchor['id'], 16)] + ([i] if i is not None else []))}
        assert 1 <= len(found) <= 2, (level, npc, found)      # an archetype may hold two bodies and show one: the gate asks whichever lives
        for v in ents.values():
            readers = [(e, sp) for e in ents.values() for sp, t, _ in e['links'] if t == v['id']] if v['type'] == 'VariableThePlayer' else []
            asks = [e for e, sp in readers if e['type'] in ('PositionDistance', 'Convo') and any(t == anchor['id'] for _, t, _ in e['links'])]
            others = {t for e, _ in readers if e['type'] == 'Convo' for sp, t, tp in e['links'] if sp == 'members' and tp == 'npc_reference'} - {anchor['id']}
            if asks and not others and all((e['type'], sp) in NEARER_PINS for e, sp in readers):
                rows.append({'leaf': int(v['id'], 16), 'parent': parent_hash(parents), 'anchors': sorted(found),
                             'name': f'{script}/{v["name"]} <- ' + ', '.join(f'{e["name"]}.{sp}' for e, sp in readers[:2])})
    rows.sort(key=lambda r: (r['leaf'], r['parent']))
    return rows


def sources(levels):
    """Header lines naming each level's export and archive."""
    return [f'//   {lv["level"]}: export SHA256 {lv["digest"]}, COMMANDS.PAK {lv["archive"]}' +
            ('' if lv['meta'] else ' (retail; same ids in the Taylor package)') for lv in levels]


def level_tables(levels, key, row_type, array, emit_row, note=None):
    """Per level `namespace gen_<LEVEL> { <row_type> <array>[]; Count }`, then the Table registry: the runtime picks
    the active level's (src/game/level_scripts.h); <array>/Count alias the reference level's (offline tests)."""
    out = []
    for lv in levels:
        rows = lv[key]
        out.append(f'namespace gen_{lv["level"]} {{')
        if note:
            out.append(note(lv))
        if rows:
            out.append(f'inline constexpr {row_type} {array}[] = {{')
            out.extend(emit_row(r) for r in rows)
            out.append('};')
        else:
            out.append(f'inline constexpr const {row_type}* {array} = nullptr;')
        out.append(f'inline constexpr unsigned Count = {len(rows)};')
        out.append('}')
    out.append('// The level each table was generated for and the archive digest (hex) it was generated from; the runtime')
    out.append('// uses a table only when the active manifest has that level and accepts that archive.')
    out.append(f'struct Table {{ const char* level; const char* archive; const {row_type}* {array[0].lower() + array[1:]}; unsigned count; }};')
    out.append('inline constexpr Table Tables[] = {')
    out.extend(f'    {{"{lv["level"]}","{lv["archive"]}",gen_{lv["level"]}::{array},gen_{lv["level"]}::Count}},' for lv in levels)
    out.append('};')
    out.append(f'inline constexpr unsigned TableCount = {len(levels)};')
    out.append(f'inline constexpr unsigned Capacity = {max(1, max(len(lv[key]) for lv in levels))};   // the largest table')
    out.append(f'// {REFERENCE}, the compile-time default (offline tests).')
    out.append(f'inline constexpr const {row_type}* {array} = gen_{REFERENCE}::{array};')
    out.append(f'inline constexpr unsigned Count = gen_{REFERENCE}::Count;')
    return out


def emit_gates(levels):
    def row(r):
        anchors = ','.join(f'{{0x{a:08X}u,0x{b:08X}u}}' for a, b in r['anchors'])
        if len(r['anchors']) < 2:
            anchors += ',{0u,0u}'
        return f'    {{0x{r["leaf"]:08X}u,0x{r["parent"]:08X}u,{{{anchors}}},{len(r["anchors"])}u,"{r["name"]}"}},'
    out = ['#pragma once', '#include <cstdint>', '// Generated by tools/trigger-manifest/generate.py from each session level\'s CATHODE export',
           '// and src/game/levels/<LEVEL>.inc:'] + sources(levels) + [
           '// VariableThePlayer entities that feed a story gate, keyed by their script pair (leaf, instance',
           '// hash), each with the authored NPC(s) (Character script pair, body+54/+58) whose nearer player the host',
           '// answers there (src/game/story_gates.cpp). M07_Pt1: reviewed one by one, each entity has exactly this one consumer. Elsewhere:',
           '// NEARER, only distance questions, conversations and facing beside that NPC. Other levels have none. Do not edit.',
           'namespace aimp::story_gate_catalog {',
           'struct Anchor { uint32_t leaf, parent; };',
           'struct Row { uint32_t leaf, parent; Anchor anchors[2]; unsigned anchorCount; const char* name; };']
    out += level_tables(levels, 'gates', 'Row', 'Rows', row)
    out += ['}  // namespace aimp::story_gate_catalog', '']
    return '\n'.join(out)


def self_test(rows):
    by_pair = {(r['leaf'], r['parent']): r for r in rows}
    tut = by_pair.get((0xF829C052, 0x7BA207BC))
    assert tut and tut['cls'] == 'S' and tut['type'] == 'PlayerTriggerBox' and tut['name'].endswith('M07_Pt1/MotionTracker_Tut'), tut
    counts = collections.Counter(r['type'] for r in rows)
    assert counts == {'PlayerTriggerBox': 491, 'Box': 460, 'PlayerUseTriggerBox': 4}, counts
    m07 = [r for r in rows if r['parent'] == 0x7BA207BC]
    assert collections.Counter(r['cls'] for r in m07 if r['type'] == 'PlayerTriggerBox')['S'] == 19, collections.Counter(r['cls'] for r in m07)
    by_name = {r['name'].split('/')[-1]: r for r in m07}
    assert by_name['Trigger_AandHSpawn']['cls'] == 'SS' and by_name['Trigger_Spawn_Upstairs_Droids']['cls'] == 'H'
    assert by_name['Trigger_No_Entry_to_internal_comms']['cls'] == 'SE'
    assert by_name['Trigger_Front_desk_convo']['cls'] == 'SE' and by_name['Trigger_Corridor_convo']['cls'] == 'SE'
    assert by_name['Trigger_Stop_Front_desk_convo']['cls'] == 'B'
    assert by_name['PlayerTriggerBox_2']['cls'] == 'P' and by_name['Trigger_Lift_Objective']['cls'] == 'native'
    for archetype, want in (('VentTraversalMarker', 'H'), ('Door_Mechanism', 'P'),
                            ('Terminal_Interaction', 'P'), ('Door_floor_vent_logic', 'P')):
        got = {r['cls'] for r in rows if r['composite'] == archetype}
        assert got == {want}, (archetype, got)
    assert any(r['composite'] == 'VentTraversalMarker' and r['paired'] for r in rows)
    # Large_Lift, Internal_Lift: the car's In_lift is the rider volume (L); its call/panel boxes stay presentation (P).
    large = [r for r in rows if r['composite'] in (LARGE_LIFT, SMALL_LIFT)]
    assert {r['cls'] for r in large if r['name'].endswith('/In_lift')} == {'L'}
    assert {r['cls'] for r in large if not r['name'].endswith('/In_lift')} == {'P'}
    maps = [r for r in rows if r['composite'] == 'ENVIRONMENT_Comms' and r['name'].split('/')[-1].startswith('PlayerTriggerMap')]
    assert maps and all(r['cls'] == 'P' for r in maps)
    assert any(r['composite'] == 'ENVIRONMENT_Comms' and r['cls'] == 'S' for r in rows)   # telescope zone streaming


# --- Lifts (lift_catalog.h) -----------------------------------------------------------------------
# Entity ids inside the shared definitions (one id per definition; every instance has the same).
LIFT_PANEL = 'LiftNumbers_1'                      # Large_Lift: the in-car floor panel (LiftNumbers)
LIFT_PANEL_ICON = 'DB209023'                      # LiftNumbers/UI_Icon_1
LIFT_PANEL_MARKER = '68A6715F'                    # LiftNumbers/PositionMarker_2 (ApplyRelativeTransform origin/destination)
LIFT_PANEL_PLAYERS = ('037B0B3E', '160B0887')     # LiftNumbers/VariableThePlayer_1 (up), _2 (down)
LIFT_BUTTON_PLAYERS = ('1C66FB9C', 'C75BC146')    # Lift_Buttons/VariableThePlayer_1, _3
LIFT_PANEL_SELECT = '52F80868'                    # LiftNumbers/UiSelectionBox_1 (UI_Icon_1 geometry: where to aim)
# The two kinds of lift, by their logic composite: the car, its floors (bottom, top), its In_lift box, its call button UI_Icons
# (front, back), their Lift_Buttons and UiSelectionBoxes. The panel in the car is the same composite in both.
LIFT_KINDS = {
    LIFT_LOGIC: {'car': LARGE_LIFT, 'floors': ('Bottom_Floor', 'Top Floor'), 'box': 'F86B5D20', 'icons': ('77A50F36', '04C35EE9'),
                 'buttons': ('Lift_Buttons_3', 'Lift_Buttons_4'), 'selects': ('9223EE65', '37610330'), 'levelLoad': 'Use_level_load_logic'},
    SMALL_LOGIC: {'car': SMALL_LIFT, 'floors': ('bottom_floor', 'top_floor'), 'box': 'D6D300A1', 'icons': ('F6F01429', '9C7BB9A1'),
                  'buttons': ('Lift_Buttons_1', 'Lift_Buttons_2'), 'selects': ('633097C4', '5601D54D'), 'levelLoad': 'use_level_load'},
}


def transform(param):
    """A TRANSFORM parameter value '<x, y, z>, <rx, ry, rz>' (CathodeLib Euler degrees)."""
    if not param or param[0] != 'TRANSFORM':
        return None
    a, b = param[1].split('>, <')
    return [float(x) for x in a.strip('<> ').split(',')], [float(x) for x in b.strip('<> ').split(',')]


def vector(param):
    return [float(x) for x in param[1].strip('<> ').split(',')] if param and param[0] == 'VECTOR' else None


def matrix(tf):
    """System.Numerics CreateFromYawPitchRoll(Y, X, Z) * CreateTranslation, row vectors (Program.cs Local)."""
    if not tf:
        return [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]]
    (px, py, pz), (rx, ry, rz) = tf
    d = math.pi / 180
    sr, cr = math.sin(rz * d / 2), math.cos(rz * d / 2)
    sp, cp = math.sin(rx * d / 2), math.cos(rx * d / 2)
    sy, cy = math.sin(ry * d / 2), math.cos(ry * d / 2)
    x = cy * sp * cr + sy * cp * sr
    y = sy * cp * cr - cy * sp * sr
    z = cy * cp * sr - sy * sp * cr
    w = cy * cp * cr + sy * sp * sr
    return [[1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y), 0],
            [2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x), 0],
            [2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y), 0],
            [px, py, pz, 1]]


def mul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


def world(comps, path, leaf=None):
    """World matrix of the instance `path` [(name, id)] (and its entity `leaf` id): each level's explicit
    position, replaced by the outermost alias override (an ALIAS in an enclosing composite whose
    alias path names that instance)."""
    chain, c = [comps.root], comps.root
    for _, eid in path:
        c = comps[c]['ents'][eid]['func']
        chain.append(c)
    ids = [eid for _, eid in path] + ([leaf] if leaf else [])
    aliases = [{e['alias']: e for e in comps[cid]['ents'].values() if e['variant'] == 'ALIAS' and e['alias']} for cid in chain]
    m = [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]]
    for k in range(len(ids)):
        own = transform(comps[chain[k]]['ents'][ids[k]]['params'].get('position'))
        for j in range(k + 1):
            a = aliases[j].get(tuple(ids[j:k + 1]))
            if a and transform(a['params'].get('position')):
                own = transform(a['params']['position'])
                break
        m = mul(matrix(own), m)       # child first: leaf * ... * outermost
    return m


def yaw_of(m):
    return math.atan2(m[2][0], m[2][2])  # forward = UnitZ * m (Program.cs Position)


# lift_policy.h kZoneLoaded, kDelayDone, kWaitZonePin
LIFT_ZONE_LOADED, LIFT_DELAY_DONE, LIFT_WAIT_PIN = 0x4E0B2147, 0x1C80983A, 0x79062CEB


def lift_zones(comps, paths):
    """(ids of a lift instance's path, floor) -> its floor's Zone: whose on_loaded the car's arrival waits for (bottom_zone_loaded, top_zone_loaded)."""
    out = {}
    for cid, c in comps.items():
        for e in c['ents'].values():
            for o, target, pin in e['links']:
                if e['type'] != 'Zone' or o != 'on_loaded' or pin not in ('bottom_zone_loaded', 'top_zone_loaded'):
                    continue
                t = c['ents'][target]
                assert e['outids'][o] == LIFT_ZONE_LOADED, e
                for path in paths.get(cid, ()):
                    ids = tuple(i for _, i in path)
                    key = ids + (t['alias'] if t['variant'] == 'ALIAS' else (target,)), int(pin == 'top_zone_loaded')
                    assert key not in out, (c['name'], e['name'])
                    out[key] = (int(e['id'], 16), parent_hash([int(i, 16) for i in ids]))
    return out


def lift_waits(ents):
    """Per floor, the LogicAll that opens the car once the floor's zone (Pin2) and the ride's own delay (Pin1) have both reported."""
    out = []
    for name in ('bottom_zone_loaded', 'top_zone_loaded'):
        source = next(e for e in ents.values() if e['name'] == name)
        (_, target, pin), = source['links']
        assert source['inids'][pin] == LIFT_WAIT_PIN, source
        t = ents[target]
        assert t['type'] == 'LogicAll' and pin == 'Pin2' and t['params'].get('num') == ('INTEGER', '2'), t
        assert {o for o, _, _ in t['links']} == {'Pin1_Synced'}, t['links']
        out.append(int(target, 16))
    return out


def lift_lives(ents):
    """Per floor, the LogicDelay whose end makes the panel of the car that stands there live again (after a ride and after a call)."""
    out = []
    for pin in ('arrived_at_bottom', 'arrived_at_top'):
        e, = (e for e in ents.values() if e['type'] == 'LogicDelay' and any((o, p) == ('on_delay_finished', pin) for o, _, p in e['links']))
        assert e['outids']['on_delay_finished'] == LIFT_DELAY_DONE, e
        out.append(int(e['id'], 16))
    return out


def build_lifts(comps):
    paths = instance_paths(comps)
    zones = lift_zones(comps, paths)
    lifts = []
    for path, logic_id in [(p, i) for i in LIFT_KINDS if i in comps for p in paths.get(i, ())]:
        kind = LIFT_KINDS[logic_id]
        by_name = {e['name']: e for e in comps[logic_id]['ents'].values()}
        # The section composite that holds this Lift_logic_Large instance carries its parameters.
        # An alias of it further out has the last word (TECH_HUB's two exit lifts are exits only by the level's own aliases).
        ids, chain = [eid for _, eid in path], [comps.root]
        for eid in ids[:-1]:
            chain.append(comps[chain[-1]]['ents'][eid]['func'])
        said = [e['params'] for j, c in enumerate(chain) for e in comps[c]['ents'].values()
                if e['variant'] == 'ALIAS' and e['alias'] == tuple(ids[j:])] + [comps[chain[-1]]['ents'][ids[-1]]['params']]
        def flag(pin):                                   # what the instance does not say, its composite's pin does
            return next((p[pin] for p in said + [by_name[pin]['params']] if p.get(pin)), ('BOOL', 'False'))[1] == 'True'
        level_load, start_top = flag(kind['levelLoad']), flag('Start_At_Top')
        floors = []
        for floor in kind['floors']:
            car = by_name[floor]
            assert car['variant'] == 'FUNCTION' and short(comps[car['func']]['name']) == kind['car'], floor
            car_path = path + [(floor, car['id'])]
            car_ids = [int(p[1], 16) for p in car_path]
            large = comps[car['func']]['ents']
            large_by_name = {e['name']: e for e in large.values()}
            box = large[kind['box']]
            assert box['type'] == 'Box' and box['name'] == 'In_lift', box
            panel = large_by_name[LIFT_PANEL]
            panel_ents = comps[panel['func']]['ents']
            assert panel_ents[LIFT_PANEL_ICON]['type'] == 'UI_Icon' and panel_ents[LIFT_PANEL_MARKER]['name'] == 'PositionMarker_2'
            assert all(panel_ents[v]['type'] == 'VariableThePlayer' for v in LIFT_PANEL_PLAYERS)
            panel_ids = car_ids + [int(panel['id'], 16)]
            box_m = world(comps, car_path, kind['box'])
            marker_m = world(comps, car_path + [(LIFT_PANEL, panel['id'])], LIFT_PANEL_MARKER)
            half = vector(box['params'].get('half_dimensions'))
            assert half and all(h > 0 for h in half), box['params']
            calls = []
            for icon, button, select in zip(kind['icons'], kind['buttons'], kind['selects']):
                assert large[icon]['type'] == 'UI_Icon' and large[select]['type'] == 'UiSelectionBox', icon
                b = large_by_name[button]
                bents = comps[b['func']]['ents']
                assert all(bents[v]['type'] == 'VariableThePlayer' for v in LIFT_BUTTON_PLAYERS)
                bparent = parent_hash(car_ids + [int(b['id'], 16)])
                calls.append({'icon': (int(icon, 16), parent_hash(car_ids)),
                              'players': [(int(v, 16), bparent) for v in LIFT_BUTTON_PLAYERS],
                              'aim': world(comps, car_path, select)[3][:3]})
            assert panel_ents[LIFT_PANEL_SELECT]['type'] == 'UiSelectionBox'
            panel_aim = world(comps, car_path + [(LIFT_PANEL, panel['id'])], LIFT_PANEL_SELECT)[3][:3]
            floors.append({
                'name': floor, 'carParent': parent_hash(car_ids),
                'box': (int(kind['box'], 16), parent_hash(car_ids)),
                'boxCenter': box_m[3][:3], 'boxYaw': yaw_of(box_m), 'half': half,
                'marker': marker_m[3][:3], 'markerYaw': yaw_of(marker_m),
                'panelIcon': (int(LIFT_PANEL_ICON, 16), parent_hash(panel_ids)), 'panelAim': panel_aim,
                'panelPlayers': [(int(v, 16), parent_hash(panel_ids)) for v in LIFT_PANEL_PLAYERS],
                'calls': calls,
            })
        # The ride is ApplyRelativeTransform(marker[from] -> marker[to]): a translation, and a turn where the cars face
        # different ways (HAB_CORPORATEPENT's small lift: half a turn).
        turn = math.remainder(floors[1]['markerYaw'] - floors[0]['markerYaw'], 2 * math.pi)
        turn = 0.0 if abs(turn) < 1e-3 else turn
        for f, (wait, live) in enumerate(zip(lift_waits(comps[logic_id]['ents']), lift_lives(comps[logic_id]['ents']))):
            floors[f]['zone'] = zones.get((tuple(ids), f), (0, 0))
            floors[f]['wait'], floors[f]['live'] = ((x, parent_hash([int(i, 16) for i in ids])) for x in (wait, live))
        assert level_load or all(f['zone'][0] for f in floors), path
        lifts.append({'name': '/'.join(p[0] for p in path[-2:]), 'parent': parent_hash([int(p[1], 16) for p in path]),
                      'levelLoad': level_load, 'startTop': start_top, 'floors': floors,
                      'delta': [floors[1]['marker'][i] - floors[0]['marker'][i] for i in range(3)], 'turn': turn})
    lifts.sort(key=lambda r: r['parent'])
    return lifts


# lift_policy.h Stand: the outputs the host gives itself where no script finds the copy. (composite, entity): its id and output links.
LIFT_PRESS = {('LiftNumbers', '3_1'): ('A7DC79E7', {('start_applied', 'up', 'trigger'), ('finished', 'close_door_up', 'close_door_up')}),
              ('LiftNumbers', '0_1'): ('641B4253', {('start_applied', 'down', 'trigger'), ('finished', 'close_door_down', 'close_door_down')}),
              ('LiftNumbers', 'ApplyRelativeTransform_2'): ('877952AB', {('triggered', 'stop_interaction', 'stop_interaction')}),
              ('LiftNumbers', 'ApplyRelativeTransform_1'): ('1A7B01DF', {('triggered', 'stop_interaction', 'stop_interaction')}),
              ('Lift_Buttons', '4_1_2_1'): ('FAA2B20E', {('start_applied', 'down_', 'down_')})}


def lift_check(lifts, rows, comps):
    """Every level: each car's In_lift is a paired catalog Box of class L, and the panel and call buttons are the ones lift_policy.h knows."""
    if lifts:
        for (composite, name), (eid, wanted) in LIFT_PRESS.items():
            ents = next(c['ents'] for c in comps.values() if c['name'].replace('/', '\\').endswith('Controls\\' + composite))
            links = {(s, ents[t]['name'], m) for s, t, m in ents[eid]['links'] if t in ents}
            assert ents[eid]['name'] == name and wanted <= links, (composite, name, links)
    pairs = {(r['leaf'], r['parent']): r for r in rows}
    for lift in lifts:
        for f in lift['floors']:
            row = pairs[f['box']]
            assert row['cls'] == 'L' and row['paired'] and row['type'] == 'Box', row
    assert len({l['parent'] for l in lifts}) == len(lifts)


# The lifts that move inside their level; every other one is a way out of it (the level transition's).
INNER_LIFTS = {
    'TECH_COMMS': ['Security_Checkpoint_Section_1/Lift_logic_Large_1'], 'ENG_REACTORCORE': ['IL3_section_1/Lift_logic_Large_1'],
    'HAB_AIRPORT': ['ENVIRONMENT_Airport_1/Lift_logic_Large_1'], 'HAB_CORPORATEPENT': ['ENVIRONMENT_CorporatePent_1/Lift_logic_1'],
    'SCI_ANDROIDLAB': ['ENVIRONMENT_AndroidLab_2/Lift_logic_1', 'ENVIRONMENT_AndroidLab_2/Lift_logic_Large_1'],
    'SCI_HUB': ['Hub_Section_1/Lift_logic_1']}


def lift_self_test(lifts, rows, comps):
    lift_check(lifts, rows, comps)
    by_name = {l['name']: l for l in lifts}
    security = by_name['Security_Checkpoint_Section_1/Lift_logic_Large_1']
    reception = by_name['Reception_Section_1/Lift_logic_Large_1']
    # The Security lift's bottom car at
    # (-5.751, 12.754, 13.973) yaw 180, its top car the override (-0.021, 12.998, 1.709) -> 13.3 m up.
    assert not security['levelLoad'] and reception['levelLoad'], (security['levelLoad'], reception['levelLoad'])
    assert abs(security['delta'][1] - 12.998) < 0.01 and abs(security['delta'][2] + 1.709) < 0.01, security['delta']
    assert abs(reception['delta'][1] - 10.0) < 0.01, reception['delta']
    bottom = security['floors'][0]
    assert abs(bottom['boxCenter'][0] + 5.75) < 0.3 and abs(bottom['boxCenter'][2] - 13.97) < 0.3, bottom['boxCenter']
    pairs = {(r['leaf'], r['parent']): r for r in rows}
    for lift in lifts:
        for f in lift['floors']:
            row = pairs[f['box']]
            assert row['cls'] == 'L' and row['paired'] and row['type'] == 'Box', row
    assert sum(1 for r in rows if r['cls'] == 'L') == 2 * len(lifts)


def emit_lifts(levels):
    def pair(p):
        return f'{{0x{p[0]:08X}u,0x{p[1]:08X}u}}'

    def vec(v):
        return '{' + ','.join(f'{x:.4f}f' for x in v) + '}'

    def lift(l):
        floors = []
        for f in l['floors']:
            calls = ','.join(f'{{{pair(c["icon"])},{{{pair(c["players"][0])},{pair(c["players"][1])}}},{vec(c["aim"])}}}' for c in f['calls'])
            floors.append(f'{{"{f["name"]}",{pair(f["box"])},{vec(f["boxCenter"])},{f["boxYaw"]:.4f}f,{vec(f["half"])},{vec(f["marker"])},'
                          f'{pair(f["panelIcon"])},{vec(f["panelAim"])},{{{pair(f["panelPlayers"][0])},{pair(f["panelPlayers"][1])}}},'
                          f'{{{calls}}},{pair(f["zone"])},{pair(f["wait"])},{pair(f["live"])}}}')
        return '\n'.join([f'    {{"{l["name"]}",0x{l["parent"]:08X}u,{"true" if l["levelLoad"] else "false"},{"true" if l["startTop"] else "false"},',
                          f'     {{{floors[0]},', f'      {floors[1]}}},{vec(l["delta"])},{l["turn"]:.4f}f}},'])
    out = ['#pragma once', '#include <cstdint>', '// Generated by tools/trigger-manifest/generate.py from each session level\'s CATHODE export:'] + \
        sources(levels) + ['// Do not edit.',
           '// Every Lift_logic_Large and Lift_logic instance: two cars (floor 0 bottom, 1 top), each a Large_Lift or Internal_Lift whose',
           '// in-car LiftNumbers panel rides "the player" by ApplyRelativeTransform from its own PositionMarker_2',
           '// (marker) to the other car\'s. World geometry composed from the export with alias overrides; script',
           '// pairs (leaf, instance hash) as 5236A0 / entity_path + PathPair resolve them (src/game/lift_rides.cpp).',
           'namespace aimp::lift_catalog {',
           'struct Pair { uint32_t leaf, parent; };',
           '// call button UI_Icon (front, back); its Lift_Buttons VariableThePlayer_1/_3; aim: its UiSelectionBox centre',
           'struct Call { Pair icon; Pair players[2]; float aim[3]; };',
           '// box: In_lift (centre, yaw radians, half extents); marker: the panel\'s PositionMarker_2; panel VariableThePlayer_1',
           '// (bound for "up" and the ride up), _2 ("down", the ride down); panelAim: the panel UiSelectionBox centre.',
           'struct Floor { const char* name; Pair box; float boxCenter[3], boxYaw, half[3]; float marker[3];',
           '               Pair panelIcon; float panelAim[3]; Pair panelPlayers[2]; Call calls[2];',
           '               // the floor\'s Zone, whose on_loaded the arriving car waits for, and the LogicAll that waits (its Pin2);',
           '               // the LogicDelay whose end makes the panel of the car that came here live (after a ride and after a call)',
           '               Pair zone, wait, live; };',
           'struct Lift { const char* name; uint32_t parent; bool levelLoad, startTop; Floor floors[2]; float delta[3];',
           '              float turn; };   // delta, turn (yaw radians): marker of the bottom car to the top car\'s']
    out += level_tables(levels, 'lifts', 'Lift', 'Lifts', lift)
    out += ['}  // namespace aimp::lift_catalog', '']
    return '\n'.join(out)


def emit(levels):
    cls_name = {'native': 'Native', 'P': 'P', 'H': 'H', 'S': 'S', 'SP': 'SP', 'N': 'N', 'SE': 'SE', 'L': 'L', 'SS': 'SS', 'B': 'B'}
    kind_name = {1: 'PTB', 2: 'PUTB', 3: 'Box'}

    def row(r):
        name = r['name'].replace('\\', '/').replace('"', "'")
        return (f'    {{0x{r["leaf"]:08X}u,0x{r["parent"]:08X}u,Kind::{kind_name[r["kind"]]},Class::{cls_name[r["cls"]]},'
                f'{"true" if r["paired"] else "false"},"{name}"}},')

    def note(lv):
        counts = collections.Counter(r['cls'] for r in lv['rows'])
        return '// Classes: ' + ', '.join(f'{c} {counts[c]}' for c in CLASSES)
    out = ['#pragma once', '#include <cstdint>', '// Generated by tools/trigger-manifest/generate.py from each session level\'s CATHODE export:'] + \
        sources(levels) + [
           '// Per level, every PlayerTriggerBox, PlayerUseTriggerBox and Box instance reachable from the level root, keyed',
           '// by the volume script pair 530640 receives (leaf, instance hash). Sorted by (leaf, parent). Do not edit.',
           'namespace aimp::trigger_catalog {',
           'enum class Kind : uint8_t { PTB = 1, PUTB = 2, Box = 3 };',
           'enum class Class : uint8_t { Native = 0, P = 1, H = 2, S = 3, SP = 4, N = 5, SE = 6, L = 7, SS = 8, B = 9 };',
           'struct Row { uint32_t leaf, parent; Kind kind; Class cls; bool paired; const char* name; };']
    out += level_tables(levels, 'rows', 'Row', 'Rows', row, note)
    out += ['}  // namespace aimp::trigger_catalog', '']
    return '\n'.join(out)


# --- Scenes (scene_catalog.h) ---------------------------------------------------------------------
# Every CAGEAnimation instance reachable from the level root. A scene is "host" (relayed, src/game/scene_relay.cpp)
# when its start input is reached upstream, through links inside its composite, from a TriggerBindCharacter that
# binds an NPC (characters -> npc_reference): a chain of NPC commands only the host runs (client replicas are
# passive), so the client's own script never reaches the start. A start reached from a player's command (a lever
# pull after CMD_HolsterWeapon on the player, a pickup) or from a volume alone stays per player (native).
# Camera outputs: outputs whose every link targets a camera (an Archetypes\Cameras composite or a camera
# entity); the relay drops them on a machine whose player is not near the scene's leading player.
CAMERA_TYPES = {'StealCamera', 'CameraPlayAnimation', 'CameraResource', 'BoneAttachedCamera', 'FixedCamera',
                'CameraShake', 'CameraPath', 'CameraPathDriven', 'HandCamera', 'CameraFinder'}
SCENE_DEPTH = 10


def _is_camera(comps, target):
    if not target:
        return False
    if target['type'] in CAMERA_TYPES:
        return True
    sub = comps.get(target['func']) if target['func'] else None
    return bool(sub and sub['name'].replace('/', '\\').startswith('Archetypes\\Cameras\\'))


def _npc_bind(comp, e):
    """A TriggerBindCharacter whose characters are NPC references only."""
    if e['type'] != 'TriggerBindCharacter':
        return False
    chars = [(t, tp) for sp, t, tp in e['links'] if sp == 'characters']
    return bool(chars) and all(tp == 'npc_reference' for _, tp in chars)


def _npc_led(comp, scene):
    incoming = collections.defaultdict(list)
    for s in comp['ents'].values():
        for sp, t, tp in s['links']:
            if sp not in ('characters', 'character', 'members'):
                incoming[t].append(s)
    frontier, seen = [scene['id']], {scene['id']}
    starts = [s for s in incoming[scene['id']] if any(t == scene['id'] and tp == 'start' for _, t, tp in s['links'])]
    frontier = [s['id'] for s in starts]
    seen |= set(frontier)
    for _ in range(SCENE_DEPTH):
        nxt = []
        for eid in frontier:
            e = comp['ents'][eid]
            if _npc_bind(comp, e):
                return True
            if e['type'] in VOLUMES:
                continue      # a volume is a player's (or NPC filter's) own cause: stop this branch
            for s in incoming[eid]:
                if s['id'] not in seen:
                    seen.add(s['id'])
                    nxt.append(s['id'])
        frontier = nxt
    return False


def build_scenes(comps):
    paths = instance_paths(comps)
    rows, seen = [], set()
    for cid, comp in comps.items():
        for e in comp['ents'].values():
            if e['type'] != 'CAGEAnimation' or cid not in paths:
                continue
            host = _npc_led(comp, e)
            cams = []
            outs = collections.defaultdict(list)
            for sp, t, tp in e['links']:
                outs[sp].append(comp['ents'].get(t))
            for sp, targets in sorted(outs.items()):
                if targets and all(_is_camera(comps, t) for t in targets):
                    cams.append(e['outids'][sp])
            assert len(cams) <= 4, (e['name'], cams)
            length = e['params'].get('anim_length')
            external = e['params'].get('use_external_time')
            timed = not (external and str(external[1]) == 'True') and 'use_external_time' not in outs and \
                not any(t == e['id'] and tp in ('pause', 'set_external_time') for x in comp['ents'].values() for _, t, tp in x['links'])
            player = 0 if (cid, e['id']) not in comps.players else 2 if bodies.waits(comp['ents'], e['id']) else 1
            for path in paths[cid]:
                parents = [int(p[1], 16) for p in path]
                pair = (int(e['id'], 16), parent_hash(parents))
                if pair in seen:
                    raise RuntimeError(f'duplicate scene pair {pair[0]:08X}:{pair[1]:08X}')
                seen.add(pair)
                labels = [p[0] for p in path][-2:] + [e['name']]
                rows.append({'leaf': pair[0], 'parent': pair[1], 'host': host, 'cams': cams, 'player': player,
                             'lengthMs': int(round(float(length[1]) * 1000)) if length else 0, 'timed': timed,
                             'name': ('/'.join(labels))[-63:].replace('\\', '/').replace('"', "'")})
    rows.sort(key=lambda r: (r['leaf'], r['parent']))
    return rows


def scene_self_test(scenes):
    by_pair = {(r['leaf'], r['parent']): r for r in scenes}
    s = by_pair.get((0xE296FDE0, 0x7BA207BC))
    assert s and s['host'] and s['name'].endswith('M07_Pt1/M07_Scene01') and s['lengthMs'] == 38067, s
    assert sorted(s['cams']) == sorted([0x7918ED80, 0x70EBDDB2]), [hex(c) for c in s['cams']]   # camera_start, camera_end
    hosts = [r['name'] for r in scenes if r['host']]
    assert hosts == ['MISSIONS_Comms_2/M07_Pt1/M07_Scene01'], hosts   # levers, pickups, cupboards stay per player


def emit_scenes(levels):
    def row(r):
        cams = ','.join(f'0x{c:08X}u' for c in r['cams'] + [0] * (4 - len(r['cams'])))
        return (f'    {{0x{r["leaf"]:08X}u,0x{r["parent"]:08X}u,{"true" if r["host"] else "false"},{r["lengthMs"]}u,'
                f'{{{cams}}},{"true" if r["timed"] else "false"},{r["player"]},"{r["name"]}"}},')

    def note(lv):
        return f'// Host scenes: {sum(1 for r in lv["scenes"] if r["host"])} of {len(lv["scenes"])}'
    out = ['#pragma once', '#include <cstdint>', '// Generated by tools/trigger-manifest/generate.py from each session level\'s CATHODE export:'] + \
        sources(levels) + [
           '// Per level, every CAGEAnimation instance reachable from the level root, keyed by its script pair (leaf,',
           '// instance hash). host: its start is reached from an NPC TriggerBindCharacter (a command chain only the',
           '// host runs), so the host decides it and SCN1 starts it on the client (src/game/scene_relay.cpp); others',
           '// stay retail. cameras: output keys whose every link targets a camera (dropped where the scene is not the',
           '// local player\'s). timed: plays by its own clock from start to end (no device holds its time or pauses it).',
           '// player: 0 the player is on none of its tracks, 1 it takes the body of the player, 2 and holds it until a prompt of its own is',
           '// answered, however long that takes. Sorted by (leaf, parent). Do not edit.',
           'namespace aimp::scene_catalog {',
           'struct Row { uint32_t leaf, parent; bool host; uint32_t lengthMs; uint32_t cameras[4]; bool timed; uint8_t player; const char* name; };']
    out += level_tables(levels, 'scenes', 'Row', 'Rows', row, note)
    out += ['inline const Row* Find(const Table& t, uint32_t leaf, uint32_t parent) {',
            '    unsigned lo = 0, hi = t.count;',
            '    while (lo < hi) { const unsigned mid = (lo + hi) / 2; const auto& r = t.rows[mid];',
            '        if (r.leaf < leaf || (r.leaf == leaf && r.parent < parent)) lo = mid + 1; else hi = mid; }',
            '    return lo < t.count && t.rows[lo].leaf == leaf && t.rows[lo].parent == parent ? &t.rows[lo] : nullptr;',
            '}',
            '}  // namespace aimp::scene_catalog', '']
    return '\n'.join(out)


# --- Movies (movie_catalog.h) ---------------------------------------------------------------------
# Every MoviePlayer instance reachable from the level root whose .usm shipped (the other MoviePlayers name files
# that are not in DATA\\UI\\MOVIES), for src/game/movie_relay.cpp. The host decides a movie at its head: the entity
# whose trigger input begins the chain, which is the movie's nearest upstream LogicOnce when the chain from it is
# linear (one starting link per entity: the LogicOnce, a timed fade, a multitrack, the movie), else the movie
# itself. probes: the PlayerTriggerBoxes its end output enables or disables, the post-movie script state both
# machines must share.
SHIPPED_MOVIES = {'cutscene_00.usm', 'cutscene_01.usm', 'cutscene_08_09_10.usm', 'cutscene_101.usm', 'cutscene_11.usm',
                  'cutscene_12.usm', 'cutscene_15.usm', 'cutscene_17.usm', 'cutscene_20.usm', 'cutscene_25.usm',
                  'cutscene_29.usm', 'cutscene_45.usm', 'cutscene_finalscene.usm', 'm14_scene07.usm'}
MOVIE_STARTS = {'trigger', 'start'}
MOVIE_PROBES = 16


def _movie_head(comp, movie):
    """(head entity, the chain from it to the movie): the movie itself when no LogicOnce leads to it linearly."""
    chain, at = [movie], movie
    for _ in range(SCENE_DEPTH):
        sources = [s for s in comp['ents'].values() if any(t == at['id'] and tp in MOVIE_STARTS for _, t, tp in s['links'])]
        if len(sources) != 1:
            break
        at = sources[0]
        chain.insert(0, at)
        if at['type'] == 'LogicOnce':
            return at, chain
    return movie, [movie]


def build_movies(comps):
    paths = instance_paths(comps)
    rows = []
    for cid, comp in comps.items():
        for e in comp['ents'].values():
            if e['type'] != 'MoviePlayer' or cid not in paths:
                continue
            file = e['params'].get('filename', ('', ''))[1].replace('\\', '/').lower()
            if file.split('/')[-1] not in SHIPPED_MOVIES:
                continue
            head, chain = _movie_head(comp, e)
            probes = {}
            for sp, t, tp in e['links']:
                target = comp['ents'].get(t)
                if sp == 'end' and target and target['type'] == 'PlayerTriggerBox' and tp in ('enable', 'disable'):
                    assert probes.get(target['id'], (None, tp))[1] == tp, (e['name'], target['name'])
                    probes[target['id']] = (target['name'], tp)
            assert len(probes) <= MOVIE_PROBES, (e['name'], len(probes))
            for path in paths[cid]:
                parent = parent_hash([int(p[1], 16) for p in path])
                labels = [p[0] for p in path][-2:] + [e['name']]
                rows.append({'leaf': int(e['id'], 16), 'parent': parent, 'head': int(head['id'], 16), 'once': head is not e,
                             'chain': [c['name'] for c in chain], 'file': file,
                             'probes': sorted((int(k, 16), v[0], v[1] == 'enable') for k, v in probes.items()),
                             'name': '/'.join(labels)[-63:].replace('"', "'")})
    rows.sort(key=lambda r: (r['leaf'], r['parent']))
    return rows


def movie_self_test(movies):
    (m,) = movies      # M30's cutscene_41.usm never shipped
    assert (m['leaf'], m['parent'], m['head'], m['once']) == (0xF4BDABF5, 0x7BA207BC, 0x86EB95B2, True), m
    assert m['chain'] == ['LogicOnce_20', 'ScreenFadeOutToBlackTimed_2', 'CS_15_Multitrack', 'Cutscene_15'], m['chain']
    states = {name: on for _, name, on in m['probes']}
    assert states['Trigger_Allow_Mission_Complete'] and states['Trigger_Open_Downstairs'] and \
        not states['Trigger_No_Entry_to_internal_comms'], states


def emit_movies(levels):
    def row(r):
        probes = [p[0] for p in r['probes']] + [0] * (MOVIE_PROBES - len(r['probes']))
        mask = sum(1 << i for i, p in enumerate(r['probes']) if p[2])
        names = ', '.join(f'{p[1]} {"on" if p[2] else "off"}' for p in r['probes'])
        return (f'    // {" -> ".join(r["chain"])}; end: {names or "no volume"}\n'
                f'    {{0x{r["leaf"]:08X}u,0x{r["parent"]:08X}u,0x{r["head"]:08X}u,{"true" if r["once"] else "false"},'
                f'{{{",".join(f"0x{p:08X}u" for p in probes)}}},0x{mask:04X}u,"{r["name"]}","{r["file"]}"}},')
    out = ['#pragma once', '#include <cstdint>', '// Generated by tools/trigger-manifest/generate.py from each session level\'s CATHODE export:'] + \
        sources(levels) + [
           '// Per level, every MoviePlayer instance whose .usm file shipped, keyed by its script pair (leaf, instance hash).',
           '// head: the entity (same instance, so same parent) whose trigger input begins the movie\'s chain; once: it is a',
           '// LogicOnce (fired flag at entity+20), else the movie itself. probes: the PlayerTriggerBoxes of that instance the',
           '// movie\'s end output enables (bit set in probeOn) or disables. Used by src/game/movie_relay.cpp. Do not edit.',
           'namespace aimp::movie_catalog {',
           f'struct Row {{ uint32_t leaf, parent, head; bool once; uint32_t probes[{MOVIE_PROBES}]; uint32_t probeOn; const char* name; const char* file; }};']
    out += level_tables(levels, 'movies', 'Row', 'Rows', row)
    out += ['}  // namespace aimp::movie_catalog', '']
    return '\n'.join(out)


def session_levels():
    """policy.json session levels, the reference level first."""
    policy = json.load(open(POLICY, encoding='utf-8'))
    names = [k for k, v in policy.items() if not k.startswith('_') and isinstance(v, dict) and v.get('session')]
    assert REFERENCE in names, names
    return [REFERENCE] + sorted(n for n in names if n != REFERENCE), policy


def accepted_archives(level, policy):
    """Archive digests the level's generated manifest accepts (policy.json accepted, else the archive the .inc
    was generated from: emit_cpp.py's canonical default)."""
    p = policy.get(level, {})
    if 'accepted' in p:
        return set(p['accepted'])
    text = open(os.path.join(LEVELS_DIR, f'{level}.inc'), encoding='utf-8').read()
    import re
    return {re.search(r'generated from COMMANDS\.PAK sha256 ([0-9a-f]{64})', text).group(1)}


def class_volumes(level, comps, paths, rows, host_scenes):
    """volumes.py for every script no hand review covers. In the reference level that review covers M07; mission 30 came with neither, so
    69 boxes were each player's script for itself."""
    if level == REFERENCE:
        volumes.apply(comps, paths, rows, host_scenes, lambda name: short(name) == 'M30_Pt01')
    else:
        volumes.apply(comps, paths, rows, host_scenes)


def generate_level(level, path, policy):
    if not os.path.exists(path):
        raise SystemExit(f'{level}: no CATHODE export at {path}; run tools\\level-manifest\\run_all.ps1 (it writes '
                         'build\\entities\\<LEVEL>.jsonl for every session level)')
    digest = hashlib.sha256(open(path, 'rb').read()).hexdigest()
    comps = load(path)
    archive = comps.meta['sha256'] if comps.meta else EXPORT_ARCHIVE
    if comps.meta and comps.meta['level'] != level:
        raise SystemExit(f'{path}: export of {comps.meta["level"]}, wanted {level}')
    if archive not in accepted_archives(level, policy):
        raise SystemExit(f'{level}: export from COMMANDS.PAK {archive}, which src/game/levels/{level}.inc does not accept')
    comps.players = bodies.of(level, accepted_archives(level, policy) | {archive})
    comps.title = level
    reference = level == REFERENCE
    rows = build(comps, reference)
    lifts = build_lifts(comps)
    inner = sorted(l['name'] for l in lifts if not l['levelLoad'])
    assert inner == INNER_LIFTS.get(level, []), (level, inner)
    scenes = build_scenes(comps)
    host_scenes = {(r['leaf'], r['parent']) for r in scenes if r['host']}
    class_volumes(level, comps, instance_paths(comps), rows, host_scenes)
    level_beats, level_probes, graph = beats.generate(comps, instance_paths(comps), {(r['leaf'], r['parent']): r['cls'] for r in rows}, host_scenes,
                                                   {l['parent'] for l in lifts if not l['levelLoad']})
    beats.device_self_test(level, level_beats)
    shuts = locks.check(level, graph, rows, level_beats)
    use_points = devices.check(level, graph, level_beats, os.path.join(LEVELS_DIR, f'{level}.inc'))
    movies = build_movies(comps)
    level_ways = ways.build(level, comps, instance_paths(comps), graph)
    if reference:
        beats.self_test(level_beats, level_probes)
        self_test(rows)
        scene_self_test(scenes)
        movie_self_test(movies)
        gates = build_gates(comps)
        assert len(gates) == len(GATES)
        lift_self_test(lifts, rows, comps)
    else:
        gates = build_nearer_gates(comps, level)
        lift_check(lifts, rows, comps)
    return {'level': level, 'digest': digest, 'archive': archive, 'meta': comps.meta, 'rows': rows, 'gates': gates, 'lifts': lifts,
            'scenes': scenes, 'beats': level_beats, 'restored': graph.restored, 'probes': level_probes, 'walks': graph.walks, 'alone': graph.alone, 'together': graph.together, 'moments': graph.moments, 'kept': sorted((graph.name(n), why) for n, why in graph.shown.items() if why), 'over': graph.over, 'shuts': shuts, 'exits': graph.exits, 'movies': movies, 'devices': use_points, 'ways': level_ways}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--check', action='store_true', help='fail when the header differs from a fresh generation')
    parser.add_argument('--jobs', type=int, default=1, help='levels at a time (17 of them, 10 s to a minute each)')
    parser.add_argument('--export', default=EXPORT, help=f'the {REFERENCE} export')
    parser.add_argument('--exports', default=EXPORTS, help='the other session levels\' exports (<LEVEL>.jsonl)')
    args = parser.parse_args()
    names, policy = session_levels()
    files = [args.export if n == REFERENCE else os.path.join(args.exports, f'{n}.jsonl') for n in names]
    if args.jobs > 1:
        from concurrent.futures import ProcessPoolExecutor
        with ProcessPoolExecutor(args.jobs) as pool:
            levels = list(pool.map(generate_level, names, files, [policy] * len(names)))
    else:
        levels = [generate_level(n, f, policy) for n, f in zip(names, files)]
    outputs = ((OUT, emit(levels)), (GATE_OUT, emit_gates(levels)), (LIFT_OUT, emit_lifts(levels)), (SCENE_OUT, emit_scenes(levels)),
               (BEAT_OUT, beats.emit(levels, sources, REFERENCE)), (MOVIE_OUT, emit_movies(levels)), (WAY_OUT, ways.emit(levels, sources, level_tables)),
               (DEVICE_OUT, devices.emit(levels, sources)))
    if args.check:
        stale = False
        for path, text in outputs:
            current = open(path, encoding='utf-8').read() if os.path.exists(path) else ''
            if current != text:
                print(f'{os.path.basename(path)} is stale; run tools/trigger-manifest/generate.py', file=sys.stderr)
                stale = True
        if stale:
            return 1
        print('trigger_catalog.h, story_gate_catalog.h, lift_catalog.h, scene_catalog.h, beat_catalog.h, movie_catalog.h, way_catalog.h and device_catalog.h up to date; every usable device is accounted for')
        return 0
    for path, text in outputs:
        if os.path.exists(path) and open(path, encoding='utf-8').read() == text:
            continue                                       # its time stays: nothing is compiled again for it
        with open(path, 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
    for lv in levels:
        print(f'{lv["level"]}: {len(lv["rows"])} rows ' + json.dumps(collections.Counter(r['cls'] for r in lv['rows'])) +
              f'; {len(lv["gates"])} story gates; {len(lv["lifts"])} lifts: ' +
              '; '.join(f'{l["name"]} delta {[round(x, 3) for x in l["delta"]]}' for l in lv['lifts']) +
              f'; {len(lv["scenes"])} scenes, host: {[s["name"] for s in lv["scenes"] if s["host"]]}' +
              f'; beats {dict(collections.Counter(r["cls"] for r in lv["beats"]))}, {len(lv["probes"])} probes' +
              f'; movies: {[(m["name"], m["chain"][0]) for m in lv["movies"]]}')
    print(f'-> {OUT}, {GATE_OUT}, {LIFT_OUT}, {SCENE_OUT}, {BEAT_OUT}, {MOVIE_OUT}, {WAY_OUT}, {DEVICE_OUT}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
