"""Which scenes take the player's body, and that nobody is held by one without being let go.

A CAGEAnimation (a scene) binds "the player" on one of its character tracks. No entity record shows that, so holds.py used to see a scene as the
player's own only when it left out one of the scene's outputs. Mission 10's end scene has none of those: the beat of the player who walked in started it
on the other machine as well, it carried that player into the room and laid it on the floor, and the get-up behind it was left out there "because it is
the partner's" (SCI_HOSPITALLOWER [M10]_EndSceneAlienCA: the host never stood up again).

scene_tracks.json lists every scene with the player on a track, read from the game's COMMANDS.PAK (tools/level-manifest --tracks, joined by --join).

The rule: for the player who did nothing a scene is all or nothing. Either nothing of the beat is left out (holds.BOTH; together.py, once the player has
been brought to it), or the scene itself is left out with the rest and the partner's copy plays it. check() walks every beat with exactly what the catalog
leaves out and ends the generation, --check included, if a step or a scene that takes the body still arrives."""
import collections
import json
import os
import sys

DATA = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'scene_tracks.json')
# A scene whose player waits in it for a press: it holds its last pose for as long as that takes (scene_relay.cpp frees nobody from it).
PROMPTS = {'UI_Icon', 'ButtonMashPrompt', 'MonitorPadInput', 'MonitorActionMap', 'Minigames', 'TerminalContent', 'PlayerUseTriggerBox', 'AccessTerminal'}
SWITCHES_ON = {'enable', 'start', 'trigger', 'show', 'start_monitor', 'apply_start'}
DATA_PINS = {'characters', 'character', 'members', 'reference', 'Marker', 'filter', 'npc_reference'}


def of(level, accepted):
    """{(composite id, scene id)} of a level's scenes with the player on a track."""
    with open(DATA, encoding='utf-8') as f:
        data = json.load(f)
    if level not in data:
        raise SystemExit(f'{level}: no scenes in scene_tracks.json; run tools\\level-manifest\\run_all.ps1')
    if data[level]['sha256'] not in accepted:
        raise SystemExit(f'{level}: scene_tracks.json was read from COMMANDS.PAK {data[level]["sha256"]}, which src/game/levels/{level}.inc does not accept')
    return {(s['composite'], s['scene']) for s in data[level]['scenes']}


def waits(ents, scene):
    """Whether the scene's outputs switch a prompt on before anything else takes the player's body over."""
    seen, todo = set(), [scene]
    while todo:
        e = ents.get(todo.pop())
        if e is None or e['id'] in seen:
            continue
        seen.add(e['id'])
        for pin, t, method in e['links']:
            x = ents.get(t)
            if x is None or pin in DATA_PINS or method in DATA_PINS:
                continue
            if x['type'] in PROMPTS and method in SWITCHES_ON:
                return True
            if x['type'] != 'CAGEAnimation' and not (x['type'] or '').startswith('CMD_'):
                todo.append(t)
    return False


def arrives(rules, starts, found):
    """What of the events `starts` still takes the body of the player who did nothing, `found` (holds.flat) left out: [name]."""
    level, taken, seen = rules.level, [], set()
    left_out = {(h['node'], h['output']): h['run'] for h in found if h['output']}
    scenes = {h['node'] for h in found if h['key'] == 0}
    todo = collections.deque((n, o, False) for n, o in starts)
    while todo and len(seen) < 20000:
        n, o, bound = at = todo.popleft()
        if at in seen:
            continue
        seen.add(at)
        if (n, o) in left_out:
            steps = left_out[n, o]
            todo.extend((r, m, False) for r, m, fires in steps if fires)
            follow = [(r, m, level.entity(r)) for r, m, fires in steps if not fires]
        else:
            follow = [(t, m, e) for t, _, m, e in rules.targets(n, o)]
        for t, m, raw in follow:
            r, e = level.resolve(t)
            if e is None:
                continue
            if e['type'] == 'CAGEAnimation' and m == 'start' and rules.has_player(r) and r not in scenes:
                taken.append(f'scene {level.name(r)}')
            elif rules.body(r, e, m, bound) == 'take':
                taken.append(f'{level.name(r)}.{m}')
            entity = level.entity(t)
            if entity is not None and entity['variant'] == 'PROXY' and m in ('proxy_enable', 'proxy_disable'):
                continue
            todo.extend(rules.events(r, e, m, bound))
    return list(dict.fromkeys(taken))


def check(rules, beats_, alone):
    """beats_, alone: [(name, starts, found)]. A beat that leaves something out for the other player and still takes that player's body."""
    bad = [f'{name}: {", ".join(taken)} still takes the other player, while the beat leaves out {"; ".join(h["text"] for h in found if h["output"])}'
           for name, starts, found in beats_ + alone if found for taken in [arrives(rules, starts, found)] if taken]
    if bad:
        raise SystemExit('a body is held without its release (bodies.py; name the beat in holds.BOTH or together.py, or leave the scene out):\n  ' + '\n  '.join(bad))


def join(folder):
    data = {}
    for name in sorted(os.listdir(folder)):
        with open(os.path.join(folder, name), encoding='utf-8') as f:
            d = json.load(f)
        data[d['level']] = {'sha256': d['sha256'], 'scenes': sorted(d['scenes'], key=lambda s: (s['name'], s['composite'], s['scene']))}
    lines = [f'  {json.dumps(level)}: {{"sha256": "{d["sha256"]}", "scenes": [\n    ' + ',\n    '.join(json.dumps(s) for s in d['scenes']) + ']}' for level, d in data.items()]
    with open(DATA, 'w', encoding='utf-8', newline='\n') as f:
        f.write('{\n' + ',\n'.join(lines) + '\n}\n')
    print(f'scene_tracks.json: {sum(len(d["scenes"]) for d in data.values())} scenes with the player in {len(data)} levels')


if __name__ == '__main__':
    if len(sys.argv) != 3 or sys.argv[1] != '--join':
        raise SystemExit('bodies.py --join <folder of tools/level-manifest --tracks>')
    join(sys.argv[2])
