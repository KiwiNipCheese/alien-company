"""Emit compact C++ level manifests from LevelManifest JSON (src/game/levels/<LEVEL>.inc + registry.inc).

usage: emit_cpp.py <json-dir> <out-dir> [--policy policy.json] [--levels A,B,...] [--report alien-choice.txt]

Each level becomes one `aimp::level_manifest::gen_<LEVEL>::Value` (game/level_manifest.h). Paths are
pooled per level (identical paths share one pool range); rows store (offset,count). Row order is the
generator's (doors: authored walk order; others: lexicographic path order), which reproduces the
hand-pinned TECH_COMMS catalogs exactly (tools/test_level_manifest.cpp).

policy.json holds what the archive cannot say: the canonical digest and accepted aliases of a level
whose installed archive is a verified append-only variant (TECH_COMMS + Taylor), which levels a
session may run in, and the Alien candidate/entry choice where the scored rule (choose_alien) is not
wanted. Non-door hack stations (Wall_Control_Package, Strongbox) become the typed Hacks table with their
authored output links (HackOutputs). Traversals: the ladder/mantle/floor-vent instances the copy replays
(traversal_rows); identityComposite/identityCharacter: the copy's private identity (choose_identity; policy.json
`identityComposite` names one by composite name).
"""
import argparse
import json
import math
import re
import struct
from pathlib import Path

HACK_KINDS = {'WallControl': 'WallControl', 'Strongbox': 'Strongbox', 'Other': 'Other'}
SPECIES = {'PLAYER': 'Player', 'PLAYER_SPAWN': 'PlayerSpawn', 'ALIEN': 'Alien', 'FACEHUGGER': 'Facehugger', 'ANDROID': 'Android',
           'ANDROID_HEAVY': 'AndroidHeavy', 'HUMAN': 'Human', 'SECURITY': 'Human', 'MELEE_HUMAN': 'Human', 'INNOCENT': 'Innocent',
           'CIVILIAN': 'Civilian', 'ACTOR': 'Actor'}


def f32(v):
    """A C++ float literal that parses to exactly float32(v)."""
    x = struct.unpack('<f', struct.pack('<f', float(v)))[0]
    if x == 0:
        return '0.f'
    for digits in range(6, 10):
        text = f'{x:.{digits}g}'
        if struct.unpack('<f', struct.pack('<f', float(text)))[0] == x:
            break
    if 'e' not in text and '.' not in text:
        text += '.'
    return text + 'f'


def pose(p):
    """x, y, z as authored (float32), yaw radians quantized to 0.01 degree (atan2 noise of a composed matrix)."""
    if not p:
        return '{0.f,0.f,0.f,0.f}'
    yaw = round(math.degrees(p[3]), 2)
    return '{' + ','.join([f32(p[0]), f32(p[1]), f32(p[2]), f32(math.radians(yaw))]) + '}'


def cstr(s):
    return 'nullptr' if s is None else '"' + s.replace('\\', '\\\\').replace('"', '\\"') + '"'


def digest(hexstr):
    assert re.fullmatch(r'[0-9a-f]{64}', hexstr), hexstr
    return '{' + ','.join(f'0x{hexstr[i:i + 2]}' for i in range(0, 64, 2)) + '}'


def table(kind, name, rows):
    if not rows:
        return f'inline constexpr const {kind}* {name}=nullptr;\ninline constexpr unsigned {name}Count=0;\n'
    body = ',\n    '.join(rows)
    return f'inline constexpr {kind} {name}[]={{\n    {body}\n}};\ninline constexpr unsigned {name}Count={len(rows)};\n'


# ---- Alien choice. The mod spawns one authored Xenomorph per level (authored_alien::Candidate) and lets
# the engine's AI drive it. The best one is the front-stage Xenomorph that the level's own script spawns
# and hands to the Alien AI director (AlienConfig presets, withdraw/tactical-position/behaviour monitors,
# the Alien audio/music monitors). Excluded: Aliens of a cinematic (Cutscenes\ composites, is_cinematic,
# spawned/despawned by a CAGEAnimation or screen fade), of a scripted sequence (despawned when its scripted
# move or animation completes; or spawned only to play an animation, with no AI binding) and backstage-only
# ones (BackstagePlayerDetection vent sweepers, is_backstage). The facts are LevelManifest's `alien` block.
AI_TYPES = {'NPC_AlienConfig', 'NPC_WithdrawAlien', 'NPC_behaviour_monitor', 'NPC_multi_behaviour_monitor', 'NPC_ForceCombatTarget',
            'AlienTacticalPosition', 'CHR_SetTacticalPosition', 'Audio_Alien_AI_Monitor', 'NPC_ResetSensesAndMemory', 'NPC_SetAlertness',
            'NPC_navmesh_type_monitor', 'Logic_Vent_Entrance', 'Music_AI_Viewcone', 'NPC_FakeSense', 'NPC_SuspiciousItem',
            'Ambient_Music_Script', 'TriggerViewCone'}
# The director-grade subset: the Alien AI's own presets, withdrawal, behaviour monitors and threat audio.
# Positioning (tactical positions, navmesh monitors) is shared with scripted glimpses and set pieces.
STRONG_AI = {'NPC_AlienConfig', 'NPC_WithdrawAlien', 'NPC_behaviour_monitor', 'NPC_multi_behaviour_monitor', 'NPC_ForceCombatTarget',
             'Audio_Alien_AI_Monitor', 'Music_AI_Viewcone', 'Ambient_Music_Script'}
SEQUENCE_TYPES = {'CAGEAnimation', 'CMD_GoTo', 'CMD_PlayAnimation'}
SEQUENCE_END_PINS = {'succeeded', 'failed', 'finished', 'complete', 'stopped', 'cut_to_black', 'despawn', 'alien_finish', 'on_finished'}


def alien_facts(i, c):
    """Classification and score of one ALIEN character (None if it is not inside a Xenomorph_NPC)."""
    a = c.get('alien')
    if a is None:
        return None
    params = a['parameters']
    # Link endpoint type: function type, or the full name of a composite (cutscene composites live under Cutscenes\).
    links = [dict(lk, short=lk['type'].split('\\')[-1], scene=lk['type'].lower().startswith('cutscenes\\')) for lk in a['links']]
    comps = [x.lower() for x in a['composites']]
    cinematic_parent = next((x for x in a['composites'] if x.lower().startswith('cutscenes\\')), None)
    into = [lk for lk in links if lk['dir'] == 'in']
    spawn_src = [lk for lk in into if lk['targetPin'] == 'spawn_npc']
    despawn_src = [lk for lk in into if lk['targetPin'] == 'despawn_npc']
    ai = sorted({lk['short'] for lk in links if lk['short'] in AI_TYPES})
    strong = [t for t in ai if t in STRONG_AI]
    sequence = lambda lk: lk['short'] in SEQUENCE_TYPES or lk['scene']  # noqa: E731
    starts = [lk for lk in links if lk['dir'] in ('out', 'bind') and (lk['short'] in ('CAGEAnimation', 'CMD_PlayAnimation') or lk['scene'])
              and lk['targetPin'] in ('start', 'apply_start', 'Start_scene')]
    hidden = [lk for lk in links if lk['dir'] == 'out' and lk['short'] == 'CHR_SetShowInMotionTracker' and lk['targetPin'] == 'set_false']
    excluded = []
    if c['backstage'] or 'Backstage' in c['labels'] or any(x.endswith('\\backstageplayerdetection') for x in comps) or params.get('is_backstage') is True:
        excluded.append('backstage-only')
    # Spawned or despawned by an in-engine animation or a cutscene composite. (A despawn at a screen fade
    # is level cleanup, e.g. a Survivor map's mission-complete fade, not a cinematic actor.)
    film = [lk for lk in spawn_src + despawn_src if lk['short'] == 'CAGEAnimation' or lk['scene']]
    if cinematic_parent or params.get('is_cinematic') is True:
        excluded.append('cinematic' + (f' ({cinematic_parent})' if cinematic_parent else ''))
    elif film:
        excluded.append('cinematic (spawned/despawned by ' + ', '.join(sorted({f"{lk['name']}.{lk['pin']}" for lk in film})) + ')')
    # Scripted sequences: an actor despawned when its scripted move/animation ends, spawned to play an
    # animation, or hidden from the motion tracker on spawn; unless the director drives it as well.
    ends = [lk for lk in despawn_src if lk['short'] in ('CMD_GoTo', 'CMD_PlayAnimation') and lk['pin'] in SEQUENCE_END_PINS]
    if not strong and ends:
        excluded.append('scripted (despawned when ' + ', '.join(sorted({f"{lk['name']}.{lk['pin']}" for lk in ends})) + ')')
    elif not strong and starts:
        excluded.append('scripted (spawned to play ' + ', '.join(sorted({lk['name'] for lk in starts})) + ')')
    elif not strong and hidden:
        excluded.append('scripted (hidden from the motion tracker on spawn)')
    director = any(not sequence(lk) for lk in spawn_src)
    front_spawn = params.get('spawns_backstage') is not True
    placed = any(c['pose'][:3])
    return {'index': i, 'label': c['labels'], 'instance': a['instance'], 'holder': a['holder'], 'excluded': excluded,
            'director': director, 'spawners': sorted({f"{lk['name']}[{lk['type']}]" for lk in spawn_src}), 'ai': ai, 'strong': strong,
            'frontSpawn': front_spawn, 'placed': placed, 'orphan': not links, 'pose': c['pose'],
            'key': (director, bool(strong), front_spawn, len(strong), len(ai), placed)}


def choose_alien(m, p):
    """(candidate index, entry index, report): the policy's labels, else the best-scored eligible Xenomorph."""
    facts = [f for f in (alien_facts(i, c) for i, c in enumerate(m['characters']) if c['species'] == 'ALIEN') if f]
    eligible = sorted((f for f in facts if not f['excluded']), key=lambda f: f['key'], reverse=True)  # stable: authored order on ties
    if 'alienCandidate' in p:
        candidate = -1 if p['alienCandidate'] is None else find_label(m, p['alienCandidate'])
        why, confidence = 'policy.json' + (': ' + p['_alienWhy'] if '_alienWhy' in p else ''), 'pinned'
    elif eligible:
        best = eligible[0]
        candidate = best['index']
        second = eligible[1] if len(eligible) > 1 else None
        # Clear winner: the runner-up loses on spawn/director/front-stage, or has at most half its director bindings.
        clear = second is None or second['key'][:3] < best['key'][:3] or 2 * second['key'][3] <= best['key'][3]
        if best['director'] and len(best['strong']) >= 2 and best['frontSpawn'] and clear:
            confidence = 'high'
        elif best['director'] and best['ai']:
            confidence = 'medium'
        else:
            confidence = 'low'
        why = ('script-spawned' if best['director'] else 'not spawned by the level script') + \
              (f", director: {', '.join(best['strong'])}" if best['strong'] else ', no director binding') + \
              (f" (+{', '.join(t for t in best['ai'] if t not in best['strong'])})" if len(best['ai']) > len(best['strong']) else '') + \
              ('' if best['frontSpawn'] else ', spawns backstage') + ('' if best['placed'] else ', placed at the origin')
        if second:
            why += f"; next: {second['instance']} ({'script' if second['director'] else 'unspawned'}, {len(second['strong'])} director)"
    else:
        candidate, confidence = -1, 'none'
        why = 'no eligible Xenomorph' + (f' ({len(facts)} excluded)' if facts else '')
    if candidate >= 0:
        assert m['characters'][candidate]['species'] == 'ALIEN', (m['level'], candidate)
    if 'alienEntry' in p:
        entry = -1 if p['alienEntry'] is None else find_label(m, p['alienEntry'])
    else:
        placed = [i for i in ([candidate] if candidate >= 0 else []) + [f['index'] for f in eligible] if any(m['characters'][i]['pose'][:3])]
        entry = placed[0] if placed else -1
    return candidate, entry, {'level': m['level'], 'candidate': candidate, 'entry': entry, 'confidence': confidence, 'why': why, 'facts': facts}


def alien_line(m, r):
    """One-line summary of the Alien choice for the generated file's header."""
    c = m['characters'][r['candidate']]['labels'] if r['candidate'] >= 0 else 'none'
    e = '' if r['entry'] < 0 or r['entry'] == r['candidate'] else f"; entry {m['characters'][r['entry']]['labels']}"
    return f"{c} [{r['confidence']}]{e}"


def report_md(reports):
    """build/alien-choice.txt: every Xenomorph of every level, classified, and the pick."""
    out = ['# Alien choice per level (generated by emit_cpp.py; facts: LevelManifest `alien` blocks)\n']
    for r in reports:
        if not r['facts']:
            continue
        out.append(f"\n## {r['level']}: {r['confidence']}\n\n{r['why']}\n\n| # | instance | holder | verdict | spawned by | director | other AI | front | placed |\n|---|---|---|---|---|---|---|---|---|\n")
        for f in r['facts']:
            verdict = 'PICK' if f['index'] == r['candidate'] else ('ENTRY' if f['index'] == r['entry'] else '; '.join(f['excluded']) or 'eligible')
            out.append(f"| {f['index']} | {f['instance']} | {f['holder'].split(chr(92))[-1]} | {verdict} | {', '.join(f['spawners']) or '-'} | "
                       f"{', '.join(f['strong']) or '-'} | {', '.join(t for t in f['ai'] if t not in f['strong']) or '-'} | "
                       f"{'y' if f['frontSpawn'] else 'backstage'} | {'y' if f['placed'] else 'origin'} |\n")
    return ''.join(out)


# ---- Traversals the copy replays (src/game/full_player_traversal.cpp keys its leaves by these definition GUIDs).
# A row is emitted only when its definition (with the composites it instances) holds every pinned id the replay
# starts: ladder_scalable's `traversal` instance and leaves/markers, the mantle's leaf/marker, the floor vent's.
TRAVERSAL_GUIDS = {'ladder': '98A16405', 'mantle': '0114A436', 'floorVent': '611975AE'}
TRAVERSAL_PINS = {
    'ladder': {'8DAE10D1', '3D475EB0', '2BDB7708', 'C866C5C1', '4EE877C0', 'C1126A4B', '79AA944C', '9BA9A978', '796883AF',
               '49B55D80', '7B080F53', 'EE7C3C52', '55FE09AE', 'D161AE07', '28318F13', '6D766FEC', '853C53C0'},
    'mantle': {'0F4ACC56', 'A3EF65A4'},
    'floorVent': {'610F176A', '5E74F703', '85A9E025', '5733FBE0', '625F95F8', '2F5221B2', 'D2DDDF86', '80A7E0A5'},
}


def traversal_rows(m):
    """(rows, skipped): the replayable traversal instances, ID-sorted walk order."""
    defs = {d['guid']: d for d in m.get('traversalDefinitions', [])}
    rows, skipped = [], []
    for t in m.get('traversals', []):
        d = defs.get(t['composite'])
        ok = (t['composite'] == TRAVERSAL_GUIDS[t['kind']] and d is not None and TRAVERSAL_PINS[t['kind']] <= set(d['pinned']))
        (rows if ok else skipped).append(t)
    return rows, skipped


# ---- The copy's private identity (src/game/full_player_identity.cpp): a TemporaryEntity of a composite definition
# whose one THE_PLAYER Character stays bodyless (not is_player, not spawned on reset) and whose other nodes are inert
# (the six node types of Archetypes\Cutscene_Actors\Ripley_3P_v4, the TECH_COMMS identity). Ripley_3P_v4 first.
IDENTITY_NODES = {'VariableBool', 'LogicGate', 'CHR_DeathMonitor', 'CHR_SetDebugDisplayName', 'Character', 'TriggerBindCharacter'}
IDENTITY_PREFERRED = 'Archetypes\\Cutscene_Actors\\Ripley_3P_v4'


def choose_identity(m, p):
    """(candidate dict or None, why)."""
    cands = m.get('identityCandidates', [])
    if 'identityComposite' in p:
        hits = [c for c in cands if c['name'] == p['identityComposite']]
        if len(hits) != 1:
            raise SystemExit(f'{m["level"]}: policy identityComposite {p["identityComposite"]!r} matches {len(hits)} candidates')
        return hits[0], 'policy.json'
    ok = [c for c in cands if len(c['characters']) == 1 and not c['characters'][0]['isPlayer'] and
          not c['characters'][0]['spawnOnReset'] and set(c['functions']) <= IDENTITY_NODES]
    ok.sort(key=lambda c: (c['name'] != IDENTITY_PREFERRED, not c['name'].lower().startswith('archetypes\\cutscene_actors\\'),
                           c['entities'], c['name']))
    if ok:
        return ok[0], 'bodyless THE_PLAYER Character among inert nodes'
    others = ', '.join(f"{c['name']} ({'is_player' if any(x['isPlayer'] for x in c['characters']) else 'active nodes'})" for c in cands)
    return None, 'no eligible THE_PLAYER composite' + (f'; rejected: {others}' if others else '')


def find_label(m, label):
    hits = [i for i, c in enumerate(m['characters']) if c['labels'] == label]
    if len(hits) != 1:
        raise SystemExit(f'{m["level"]}: policy label {label!r} matches {len(hits)} characters')
    return hits[0]


def emit(m, policy, out_dir):
    level = m['level']
    ident = re.sub(r'[^A-Za-z0-9_]', '_', level)
    production = re.split(r'[\\/]PRODUCTION[\\/]', m['source'], flags=re.I)[-1]
    directory = re.sub(r'[\\/]WORLD[\\/]COMMANDS\.PAK$', '', production, flags=re.I).replace('/', '\\')
    pool, index = [], {}

    def ref(path):
        key = tuple(path)
        if key not in index:
            index[key] = (len(pool), len(path))
            pool.extend(path)
        off, n = index[key]
        assert off < 65536 and 0 < n < 65, (level, off, n)
        return f'{{{off},{n}}}'

    p = policy.get(level, {})
    canonical = p.get('canonical', m['sha256'])
    accepted = p.get('accepted', [canonical])
    if m['sha256'] not in accepted or canonical not in accepted:
        raise SystemExit(f'{level}: generated from {m["sha256"]}; policy.json accepts {accepted} (canonical {canonical})')

    doors = [ref(d['path']) for d in m['doors']]
    pickups = [f"{{{ref(x['path'])},{'true' if x['spawner'] else 'false'}}}" for x in m['pickups']]
    door_tools = [t for t in m['tools'] if t['package'] and len(t['sideCandidates'] or []) == 1]
    tools = [f"{{{ref(t['package'])},0x{t['sideCandidates'][0]['id']}u}}" for t in door_tools]
    hiding = [ref(h['path']) for h in m['hiding']]
    chars = [f"{{0x{c['leaf']}u,0x{c['pair']}u,Species::{SPECIES.get(c['species'], 'Unknown')},{'true' if c['backstage'] else 'false'},"
             f"{ref(c['path'])},{pose(c['pose'])}}}" for c in m['characters']]
    arrivals = [f"{{{cstr(c['labels'].split(' / ')[-2])},{pose(c['pose'])}}}" for c in m['characters']
                if c['holder'].endswith('SpawnPositionSelect')]
    switches = [f"{{{ref(s['path'])},{cstr(s['level'])}}}" for s in m['switches']]

    # Alien candidate and entry: policy labels, else the scored choice (choose_alien). Entry: the
    # candidate's own authored transform when it is not the origin placeholder, else the next eligible
    # Xenomorph that has one.
    candidate, entry, alien_report = choose_alien(m, p)
    entry_pose = pose(m['characters'][entry]['pose']) if entry >= 0 else '{0.f,0.f,0.f,0.f}'
    other_tools = len(m['tools']) - len(tools)
    hacks, hack_outputs = [], []
    for h in m['hackStations']:
        if not h['package'] or len(h['sideCandidates']) != 1:
            raise SystemExit(f"{level}: hack station {h['station']!r} has no unique Wall_Control_Package side ({h['package']}, {h['sideCandidates']})")
        # Outbound links only; inside a prop, links into its own interface variables just forward the
        # package's parameters (KeyCode, HackingDifficulty, ...) and are not outputs.
        outs = [o for o in h['outputs'] if o['dir'] == 'out' and not (o['where'].startswith('inner:') and o['type'] == 'VARIABLE')]
        start = len(hack_outputs)
        for o in outs:
            label = f"{o['name']}[{o['type'].split(chr(92))[-1]}]"
            hack_outputs.append(f"{{{cstr(o['pin'])},{ref(o['target']) if o['target'] else '{0,0}'},{cstr(o['targetPin'])},{cstr(label)}}}")
        assert start < 65536 and len(outs) < 256, (level, h['station'])
        hacks.append(f"{{HackKind::{HACK_KINDS[h['kind']]},{ref(h['stationPath'])},{ref(h['package'])},0x{h['sideCandidates'][0]}u,"
                     f"{5 if h['mechanism'] == 'HACKING' else 8},{h['difficulty'] or 0},{start},{len(outs)}}}")
    if len(hacks) != other_tools:
        raise SystemExit(f'{level}: {len(hacks)} typed hack stations vs {other_tools} non-door hack mechanisms')
    trav, trav_skipped = traversal_rows(m)
    traversals = [f"{{{ref(t['path'])},0x{t['composite']}u}}" for t in trav]
    kinds = {k: sum(1 for t in trav if t['kind'] == k) for k in TRAVERSAL_GUIDS}
    identity, identity_why = choose_identity(m, p)
    identity_line = (f"{identity['name']} {identity['guid']} / {identity['characters'][0]['name']} {identity['characters'][0]['id']} ({identity_why})"
                     if identity else f'none ({identity_why})')

    text = [f'// Generated by tools/level-manifest (LevelManifest.dll + emit_cpp.py). Do not edit.\n'
            f'// Level {level} (PRODUCTION\\{directory}); generated from COMMANDS.PAK sha256 {m["sha256"]}.\n'
            f'// {len(doors)} doors, {len(pickups)} pickups, {len(tools)} door hack stations ({other_tools} other hack '
            f'mechanisms), {len(hiding)} hiding paths, {len(chars)} characters, {len(arrivals)} arrivals, {len(switches)} level exits.\n'
            f'// Alien: {alien_line(m, alien_report)}\n'
            f'// Traversals: {len(traversals)} (ladder {kinds["ladder"]}, mantle {kinds["mantle"]}, floor vent {kinds["floorVent"]})'
            + (f'; {len(trav_skipped)} skipped (definition lacks the replay ids)' if trav_skipped else '') + '\n'
            f'// Identity: {identity_line}\n'
            '#pragma once\n#include "game/level_manifest.h"\n'
            f'namespace aimp::level_manifest::gen_{ident} {{\n']
    text.append(f'inline constexpr Digest Accepted[]={{\n    {(","+chr(10)+"    ").join(digest(d) for d in accepted)}\n}};\n')
    text.append(table('PathRef', 'Doors', doors))
    text.append(table('PickupRef', 'Pickups', pickups))
    text.append(table('ToolRef', 'Tools', tools))
    text.append(table('PathRef', 'Hiding', hiding))
    text.append(table('CharacterRef', 'Characters', chars))
    text.append(table('ArrivalRef', 'Arrivals', arrivals))
    text.append(table('SwitchRef', 'Switches', switches))
    text.append(table('HackRef', 'Hacks', hacks))
    text.append(table('HackOutputRef', 'HackOutputs', hack_outputs))
    text.append(table('TraversalRef', 'Traversals', traversals))
    if pool:
        rows = [','.join(f'0x{v:08X}u' for v in pool[i:i + 8]) for i in range(0, len(pool), 8)]
        text.append('inline constexpr uint32_t Pool[]={\n    ' + ',\n    '.join(rows) + '\n};\ninline constexpr unsigned PoolCount=' + str(len(pool)) + ';\n')
    else:
        text.append('inline constexpr const uint32_t* Pool=nullptr;\ninline constexpr unsigned PoolCount=0;\n')
    text.append(f'inline constexpr Manifest Value{{{cstr(level)},{cstr(directory)},\n    {digest(canonical)},\n    {{Accepted,{len(accepted)}}},'
                f'{"true" if p.get("session") else "false"},Pool,PoolCount,\n'
                '    {Doors,DoorsCount},{Pickups,PickupsCount},{Tools,ToolsCount},{Hiding,HidingCount},\n'
                '    {Characters,CharactersCount},{Arrivals,ArrivalsCount},{Switches,SwitchesCount},\n'
                f'    {candidate},{"true" if entry >= 0 else "false"},{entry_pose},{other_tools},\n'
                '    {Hacks,HacksCount},{HackOutputs,HackOutputsCount},{Traversals,TraversalsCount},\n'
                f'    0x{identity["guid"] if identity else "00000000"}u,0x{identity["characters"][0]["id"] if identity else "00000000"}u}};\n}}\n')
    out = out_dir / f'{level}.inc'
    out.write_text(''.join(text), encoding='utf-8', newline='\n')
    return ident, out, alien_report


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('json_dir')
    ap.add_argument('out_dir')
    ap.add_argument('--policy', default=str(Path(__file__).with_name('policy.json')))
    ap.add_argument('--levels', default='')
    ap.add_argument('--report', default='', help='write the Alien choice report (markdown) here')
    a = ap.parse_args()
    policy = json.loads(Path(a.policy).read_text(encoding='utf-8'))
    policy = {k: v for k, v in policy.items() if not k.startswith('_')}
    out_dir = Path(a.out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    wanted = [x for x in a.levels.split(',') if x]
    files = sorted(f for f in Path(a.json_dir).glob('*.json') if not f.name.startswith('_'))
    emitted, reports = [], []
    for f in files:
        m = json.loads(f.read_text(encoding='utf-8'))
        if m.get('schema', 1) < 4:
            raise SystemExit(f'{f}: schema {m.get("schema")} lacks the traversal/identity facts; regenerate with LevelManifest.dll')
        if wanted and m['level'] not in wanted:
            continue
        ident, out, report = emit(m, policy, out_dir)
        reports.append(report)
        emitted.append((m['level'], ident))
        print(out, out.stat().st_size, 'bytes')
    missing = set(wanted) - {lvl for lvl, _ in emitted}
    if missing:
        raise SystemExit(f'no JSON for {sorted(missing)}')
    reg = ['// Generated by tools/level-manifest/emit_cpp.py. Do not edit. The levels the DLL carries.\n#pragma once\n']
    reg += [f'#include "game/levels/{lvl}.inc"\n' for lvl, _ in emitted]
    reg.append('namespace aimp::level_manifest {\ninline constexpr const Manifest* Generated[]={\n    ' +
               ',\n    '.join(f'&gen_{ident}::Value' for _, ident in emitted) + '\n};\n}\n')
    (out_dir / 'registry.inc').write_text(''.join(reg), encoding='utf-8', newline='\n')
    print(out_dir / 'registry.inc', len(emitted), 'levels')
    if a.report:
        Path(a.report).write_text(report_md(reports), encoding='utf-8', newline='\n')


if __name__ == '__main__':
    main()
