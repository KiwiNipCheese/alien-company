"""The campaign's level changes, for the mission_starts_* scenarios: which mission end and which exit of which level lead where.

    python tools/level-state/campaign.py            # writes campaign.json beside this file
    python tools/level-state/campaign.py --check    # fails if it would change

Input: tools/level-manifest/build/entities/<LEVEL>.jsonl (run_all.ps1). A row names, as <leaf>:<instance>, three entities of the old level:
`complete` (SetFloat_1 of the level's own MissionComplete: the next mission's number, the objectives cleared), `lock`
(TriggerBindCharacter_1 of the exit's SwitchLevel: the player stands still) and `go` (SetNextLoadingMovie_1: loading film, fade, arrival
point, level). `press`: what the exit's button does when a player has pressed it (outputs of the device as <leaf>:<key>:<instance>, exits.py): from
there on the level's own script does the rest, the mission's end included; null where nobody presses anything. `gate`: the proxies the mission enables when that press may end it
(<leaf>:<instance>:<pin>). `at`: where the exit stands; its fade and timers need its zone, so a player has to be near.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'trigger-manifest'))
import beats  # noqa: E402
import exits as presses  # noqa: E402
import generate  # noqa: E402

ENTITIES = os.path.join(HERE, '..', 'level-manifest', 'build', 'entities')
OUT = os.path.join(HERE, 'campaign.json')
# (level, number of the mission that follows its end, next level, arrival point), in the order they are played.
HOPS = [('BSP_TORRENS', 4.1, 'HAB_AIRPORT', 0), ('HAB_AIRPORT', 6.2, 'TECH_HUB', 0), ('TECH_HUB', 7.1, 'TECH_COMMS', 0),
        ('TECH_COMMS', 7.2, 'TECH_HUB', 3), ('TECH_HUB', 9.1, 'SCI_HUB', 2), ('SCI_HUB', 9.2, 'SCI_HOSPITALUPPER', 0),
        ('SCI_HOSPITALUPPER', 10.1, 'SCI_HOSPITALLOWER', 1), ('SCI_HOSPITALLOWER', 11.1, 'SCI_ANDROIDLAB', 1),
        ('SCI_ANDROIDLAB', 12.1, 'SCI_HUB', 5), ('SCI_HUB', 12.3, 'HAB_SHOPPINGCENTRE', 4), ('HAB_SHOPPINGCENTRE', 13.1, 'BSP_LV426_PT01', 0),
        ('BSP_LV426_PT01', 13.2, 'BSP_LV426_PT02', 0), ('BSP_LV426_PT02', 14.1, 'HAB_SHOPPINGCENTRE', 8), ('HAB_SHOPPINGCENTRE', 14.2, 'TECH_HUB', 5),
        ('TECH_HUB', 14.3, 'TECH_RND', 0), ('TECH_RND', 14.4, 'TECH_RND_HZDLAB', 0), ('TECH_RND_HZDLAB', 16.1, 'HAB_AIRPORT', 5),
        ('HAB_AIRPORT', 16.2, 'HAB_SHOPPINGCENTRE', 1), ('HAB_SHOPPINGCENTRE', 21.1, 'SCI_HUB', 6), ('SCI_HUB', 21.2, 'SCI_ANDROIDLAB', 2),
        ('SCI_ANDROIDLAB', 22.1, 'TECH_MUTHRCORE', 0), ('TECH_MUTHRCORE', 25.1, 'ENG_REACTORCORE', 0),
        ('ENG_REACTORCORE', 25.2, 'ENG_ALIEN_NEST', 0), ('ENG_ALIEN_NEST', 25.3, 'ENG_REACTORCORE', 3), ('ENG_REACTORCORE', 27.1, 'SCI_HUB', 1),
        ('SCI_HUB', 27.2, 'SCI_HOSPITALLOWER', 0), ('SCI_HOSPITALLOWER', 27.3, 'SOLACE', 0), ('SOLACE', 30.1, 'TECH_COMMS', 1),
        ('TECH_COMMS', 32.1, 'HAB_CORPORATEPENT', 0), ('HAB_CORPORATEPENT', 32.2, 'HAB_AIRPORT', 4), ('HAB_AIRPORT', 33.1, 'ENG_TOWPLATFORM', 0),
        ('ENG_TOWPLATFORM', 34.1, 'BSP_TORRENS', 2)]
# Ways outside the story's order that a scenario needs: (level, None, next level, arrival point). `mission` and `complete` are null.
EXTRA = [('TECH_HUB', None, 'HAB_SHOPPINGCENTRE', 3)]
COMPLETE, SWITCH = 'Archetypes\\Script\\Mission\\MissionComplete', 'Archetypes\\Script\\Mission\\SwitchLevel'


def value(level, node, pin):
    """What a composite instance's pin is given: its own parameter, or the enclosing composite's variable it is linked to."""
    e = level.entity(node)
    for source, target, _ in e['links']:
        if source == pin:
            v = level.entity(node[:-1] + (target,))
            if v and v['variant'] == 'VARIABLE':
                outer = value(level, node[:-1], v['name']) if len(node) > 1 else None
                return outer if outer is not None else (v['params'].get(v['name']) or ('', None))[1]
    found = e['params'].get(pin)
    return found[1] if found else None


def used(level, node):
    """The exit is part of a lift or a train in the level."""
    return len(node) >= 3 and level.entity(node[:1])['name'].startswith('ENVIRONMENT')


def place(comps, level, node):
    path = [(level.entity(node[:k])['name'], node[k - 1]) for k in range(1, len(node) + 1)]
    return [round(v, 2) for v in generate.world(comps, path)[3][:3]]


def leaf(level, node, name):
    ents = level.comps[level.entity(node)['func']]['ents']
    return '%08X:%08X' % level.pair(node + (next(i for i, e in ents.items() if e['name'] == name and e['variant'] == 'FUNCTION'),))


def press(level, ids, row):
    if row is None:
        return None
    ways = [(n, o) for n, o, fires in row['steps'] if fires and not o.startswith('close_door')] + [(row['node'], row['output'])]
    return ['%08X:%08X:%08X' % (level.pair(n)[0], ids[o], level.pair(n)[1]) for n, o in ways]


def gates(level, ids, row, end):
    """The proxies through which the exit's press reaches the mission's end: the mission enables them when it may end (M07's box before the lift)."""
    if row is None or end is None:
        return None
    out, frontier, seen = [], [(row['exit'][:-1], o, ()) for o in level.outputs(row['exit'][:-1])], set()
    while frontier:
        node, output, via = frontier.pop(0)
        for source in [node] + level.redirects.get(node, []):
            e = level.entity(source)
            through = via + ((source,) if e['variant'] == 'PROXY' else ())
            for o, target, _ in e['links'] if e else ():
                if o != output:
                    continue
                t, x = level.resolve(source[:-1] + (target,))
                if x is None or (t, _, through) in seen:
                    continue
                seen.add((t, _, through))
                if t == end:
                    out += [p for p in through if p not in out]
                elif x['variant'] == 'VARIABLE' and len(t) > 1:
                    frontier.append((t[:-1], x['name'], through))
                elif x['type'] in beats.LOGIC | beats.VARIABLES | beats.OBJECTIVE:
                    frontier += [(t, y, through) for y in level.outputs(t)]
    return ['%08X:%08X:%08X' % (*level.pair(p), ids['proxy_enable']) for p in out]


def rows():
    out = {}
    for source in sorted({h[0] for h in HOPS + EXTRA}):
        comps = generate.load(os.path.join(ENTITIES, source + '.jsonl'))
        level = beats.Level(comps, generate.instance_paths(comps), {}, set())
        ends, exits = [], []
        ids, pressed = beats.pin_ids(comps), {r['exit']: r for r in presses.find(level)[0] if r['first']}
        for path, cid in level.where.items():
            for e in comps[cid]['ents'].values():
                if e['variant'] != 'FUNCTION' or e['func'] not in comps:
                    continue
                node, what = path + (e['id'],), level.definition(e)
                if what == COMPLETE:
                    ends.append((float(value(level, node, 'NextMissionNumber') or 0), node))
                elif what == SWITCH:
                    name = (value(level, node, 'LevelName') or '').replace('/', '\\').split('\\')[-1].upper()
                    exits.append((name, int(float(value(level, node, 'SpawnPositionNumber') or 0)), node))
        for hop in HOPS + EXTRA:
            if hop[0] != source:
                continue
            end = next(n for number, n in ends if abs(number - hop[1]) < 0.01) if hop[1] else None
            # A lift or a train of a section before the developers' bare SWITCHLVL_ nodes: that is what a player uses.
            way = max((n for name, spawn, n in exits if (name, spawn) == hop[2:]), key=lambda n: used(level, n))
            out[hop] = {'from': source, 'mission': hop[1], 'to': hop[2], 'spawn': hop[3], 'end': level.name(end) if end else None, 'exit': level.name(way),
                        # where it stands; none for a node of the mission script, whose mission end takes the exit itself
                        'at': place(comps, level, way[:-1]) if used(level, way) else None,
                        'complete': leaf(level, end, 'SetFloat_1') if end else None, 'lock': leaf(level, way, 'TriggerBindCharacter_1'),
                        'go': leaf(level, way, 'SetNextLoadingMovie_1'), 'press': press(level, ids, pressed.get(way)),
                        'gate': gates(level, ids, pressed.get(way), end)}
    return [out[h] for h in HOPS + EXTRA]


def main():
    text = '[\n' + ',\n'.join(' ' + json.dumps(r) for r in rows()) + '\n]\n'
    if '--check' in sys.argv:
        if open(OUT, encoding='utf-8').read() != text:
            raise SystemExit('campaign.json is out of date')
        return
    with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    print(f'{len(HOPS)} level changes')


if __name__ == '__main__':
    main()