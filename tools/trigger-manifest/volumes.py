"""Classes for the volumes no hand review covers, from what each one's outputs lead to (generate.py classify).

TECH_COMMS's mission volumes were reviewed by hand; every other level's ran as retail on both machines, so a story box
one player entered moved only part of the script. The walk of beats.py says what a volume reaches, and the class follows:

  N    a Box whose filters let only NPCs through
  SP   it takes the player's own body (TriggerBindCharacter on VariableThePlayer: an animation, a scene): host-led
       (a command that leaves the body alone, beats.LIGHT, or that is meant for whoever stands there, OWN, does not count:
       both were SP for a while, so the Torrens' flyby waited for the host and a frost jet the host walked into hurt
       the friend)
  S    an effect without a channel of its own (beats.STORY), a movie, a checkpoint
  H    NPCs, doors, lifts, host scenes only: those have their channels
  B    an S or H that only shuts the way behind a player: it waits for both
       (ways.py has the ways that wait without a class of their own, and the walls each game raises for its own player: P)
  P    camera, HUD, sound, light, or nothing. But what throws the player down or hurts him may have story behind it (TECH_HUB's explosion was
       P for a while, and the mission stood still for the host): then it is S and one of holds.ALONE, or a story moment (moments.py: P, its
       output is a beat for both), or stands in OWN_STORY with a
       reason. Anything else ends the generation (settled).
  native  a level exit (the level transition owns it), or a walk that says nothing

`python volumes.py` scores the rules against the hand review (--verbose: every difference)."""
import collections
import re
import sys

import beats
import holds
import moments
import together
import ways

CHANNEL = {'npc', 'door', 'lift', 'scene'}
# Scenes both players must get whoever walks in first (twin m02_fall_together: a change for devices had made the
# fall each player's own).
SHARED_SCENES = {(0xFFA484A0, 0x5F472BEB): ('S', 'M04 FALL_FALL'), (0xEC9917A6, 0x5F472BEB): ('S', 'M04 FALL_shake')}
MAP = {'Display_Element_On_Map', 'Map_Floor_Change'}        # what this player has seen of the map


# What hurts or heals is for the player who stands there, never for both.
HARM = {'CHR_TakeDamage', 'CHR_SetHealth', 'CMD_Die', 'VentTraversalMarker'}
OWN = beats.LIGHT | HARM | {'CHR_GetHealth', 'Logic_Vent_Entrance', 'Sound', 'SoundSetSwitch'}
AREA = 'area'        # a Box no filter listens to: a place other nodes read (safe zones, vent ranges), not a trigger


# What a box behind a player's own body may set off without being story, and the boxes left as they are, each with its reason.
BEHIND = {'objective', 'door', 'zone', 'speech', 'device', 'proxy', 'scene', 'lift', 'exit'}
OWN_STORY = {'Platform_Section_1/FallOffLadder': 'the falling lift of mission 33 is one thing with its other boxes and its way out, and decided with them'}
# Boxes both players must stand in (class B with an exit output, trigger_policy.h Both). By name, with the reason.
BOTH_INSIDE = {
    'M30_Pt01/Trigger_Airlock_InnerDoor_Close': 'the airlock to the array: it shut the second player out, and took his body wherever he stood',
    'M30_Pt01/Trigger_Airlock_OuterDoor_Close': 'the same airlock on the way back'}


def rules(level):
    if not hasattr(level, 'body_rules'):
        level.body_rules = holds.Holds(level)
    return level.body_rules


def player_only(ents, tvf):
    return not beats.npc_filter(ents, tvf)


def heard(level, node, output):
    """What a Box's event reaches; a CompoundVolume in between is only the sum of several boxes."""
    for target, method in level.links(node, output):
        t, x = level.resolve(target)
        if x is not None and x['type'] == 'CompoundVolume':
            yield from ((q, m, True) for o in level.outputs(t) if o == 'event' for q, m in level.links(t, o))
        else:
            yield target, method, False


def starts(level, path, e):
    """[(node, output)] a player entering or leaving the volume fires; None: only NPCs pass it."""
    node = path + (e['id'],)
    outs = [(node, o) for o in level.outputs(node)]
    if e['type'] != 'Box':
        return outs
    ents, kept, filters = level.comps[level.where[path]]['ents'], [], 0
    for n, o in outs:
        for target, method, _ in heard(level, n, o):
            t, x = level.resolve(target)
            if x is not None and x['type'] == 'TriggerVolumeFilter':
                filters += 1
                home = level.comps[level.where[t[:-1]]]['ents']
                if player_only(home, x):
                    kept += [(t, y) for y in level.outputs(t)]
    return None if filters and not kept else kept if filters else AREA


THINGS = re.compile(r'\\(GatingTools|Weapons)\\|^Cutscenes\\')


def comes_out(level, node, pin):
    """Outputs of a scene or a tool in the level (THINGS) that its input pin sets off in the end, animations included."""
    ents = level.comps[level.entity(node)['func']]['ents']
    todo, out = [x['id'] for x in ents.values() if x['variant'] == 'VARIABLE' and x['name'] == pin], set()
    seen = set(todo)
    while todo:
        x = ents[todo.pop()]
        for sp, t, tp in x['links']:
            if t not in ents or t in seen or sp in beats.DATA_PINS or tp in ('reference', 'disable', 'stop', 'apply_stop', 'reset', 'purge'):
                continue
            if ents[t]['variant'] == 'VARIABLE':
                out.add(ents[t]['name'])
            else:
                seen.add(t)
                todo.append(t)
    return sorted(out & set(level.outputs(node)))


def reach(level, begin, through_state, composites=True):
    found = collections.defaultdict(list)
    for node, output in begin:
        for cat, hits in beats.walk(level, node, output, through_state).items():
            found[cat] += hits
    begun = set(begin)
    for t, method in [h for hits in found.values() for h in hits] if composites else ():
        t, x = level.resolve(t)
        if x is not None and x['func'] in level.comps and THINGS.search(level.definition(x)):
            more = [(t, o) for o in comes_out(level, t, method) if (t, o) not in begun]
            begun |= set(more)
            for node, output in more:
                for cat, hits in beats.walk(level, node, output, through_state).items():
                    found[cat] += hits
    return found


def hurts_who_enters(level, begin):
    """The box itself strikes whoever walks in: damage or death that names no character (its `character` pin is free, no TriggerBindCharacter on the
    way) falls on the event's own subject. For the friend's copy that is the host's player, who lends it his name in a level without an identity
    composite (trigger_policy.h StandsIn): the friend fell down M21's lift shaft and the host took the blow."""
    todo, seen = list(begin), set()
    while todo:
        at = todo.pop()
        if at in seen or len(seen) > 400:
            continue
        seen.add(at)
        for t, method in level.links(*at):
            t, x = level.resolve(t)
            if x is None:
                continue
            if x['type'] in ('CHR_TakeDamage', 'CMD_Die') and method in ('trigger', 'apply_start') and not any(sp == 'character' for sp, _, _ in x['links']):
                return True
            if x['type'] in beats.LOGIC and method not in ('reset', 'purge', 'abort', 'stop'):
                todo += [(t, o) for o in level.outputs(t)]
    return False


def effects(level, path, e):
    """(categories, the other volumes it switches, class so far) of one volume; the categories leave `volume` out."""
    node, begin = path + (e['id'],), starts(level, path, e)
    if begin is None:
        return set(), set(), 'N'
    if begin == AREA:
        return set(), set(), 'native'
    causal, full = reach(level, begin, False), reach(level, begin, True)
    cats, others = set(), set()
    commands = beats.player_commands(level, reach(level, begin, False, False).get('player', ()))   # a scene in a composite is both players' (S)
    own = {(t, m) for t, m, kind in beats.player_commands(level, full.get('player', ())) if kind in OWN}
    for cat, hits in full.items():
        for t, method in hits:
            x = level.resolve(t)[1]
            if (level.resolve(t)[0], method) in own:
                cats.add('player')
                continue
            kind = x['type'] if x else None
            if cat == 'volume':
                if t != node:
                    others.add(t)
            elif cat == 'sight' or cat == 'world' and kind in MAP:
                cats.add('player')
            elif cat != 'logic':
                cats.add(cat)
    exits = [level.resolve(t)[1] for t, _ in causal.get('exit', ())]
    if any(x and 'SwitchLevel' in (x['type'], level.definition(x).split('\\')[-1]) for x in exits):
        return cats, others, 'native'
    if any(kind not in OWN for _, _, kind in commands):
        return cats, others, 'SP'
    if not cats & (beats.STORY - {'volume'}) and hurts_who_enters(level, begin):
        return cats, set(), 'P'
    hurts = any(kind in HARM for _, _, kind in commands)
    if not hurts:
        if cats & (beats.STORY - {'volume'}) or 'movie' in causal or 'exit' in causal:
            return cats, others, 'S'
        if cats & CHANNEL:
            return cats, others, 'H'
    behind = rules(level).behind(begin)
    if behind.get('body') and BEHIND & set(behind):
        name = level.name(node)
        if moments.is_story(level, node):
            return cats, set(), 'P'
        if any(name + '.' + o in holds.ALONE for _, o in begin):
            return cats | set(behind) - {'body', 'logic'}, set(), 'S'
        if name not in OWN_STORY:
            raise SystemExit(f'{name}: a box that takes the player who walks in, with story behind it: ' + '; '.join(f'{c}: {", ".join(behind[c][:3])}' for c in sorted(BEHIND & set(behind))) +
                             ' (holds.py ALONE makes it S and the body its own; or volumes.py OWN_STORY with a reason)')
    return cats, set() if hurts else others, 'P'


SHUT = ('force_close', 'lock_door')


def shuts_behind(level, path, e):
    """All the box does is shut a door or an iris behind who walked in (and say a line): nothing waits for it, so it can wait for the
    second player, who else is locked out (SCI_HOSPITALUPPER: the vent iris, 3.5 m behind the box, never opened again)."""
    begin = starts(level, path, e)
    if e['type'] != 'PlayerTriggerBox' or not begin or any(o != 'on_entered' for _, o in begin):
        return False
    node, doors = path + (e['id'],), 0
    for cat, hits in reach(level, begin, True).items():
        for t, method in hits:
            if level.resolve(t)[0] == node or cat in ('ambient', 'speech', 'logic'):
                continue
            if cat != 'door' or method not in SHUT:
                return False
            door = level.resolve(t)[0]                       # nor may anything wait for the door to have shut
            if any(set(beats.walk(level, door, o)) - {'ambient', 'speech'} for o in level.outputs(door) if 'clos' in o or o.startswith('lock')):
                return False
            doors += 1
    return doors > 0


def scripted(name):
    """The level's own scripts: its missions and its sections (not the archetypes, which generate.py names)."""
    return beats.norm(name).startswith(('SCRIPT_', 'LEVEL_Composites\\', 'AYZ\\Levels\\', 'ENVIRONMENT'))


def classes(level, where=scripted):
    """{node: (class, categories)} of every volume in the level's own scripts. A volume that switches another one on or off
    matters as much as that one does: S for a replayed one (the client's must be switched too), H for a host-only one."""
    import generate as g
    found = {}
    for path, cid in level.where.items():
        if where(level.comps[cid]['name']):
            for e in level.comps[cid]['ents'].values():
                if e['type'] in g.VOLUMES:
                    found[path + (e['id'],)] = effects(level, path, e)
    cls = {n: c for n, (_, _, c) in found.items()}
    changed = True
    while changed:
        changed = False
        for n, (_, others, _) in found.items():
            if cls[n] not in ('P', 'H'):
                continue
            targets = {cls.get(t, level.volumes.get(level.pair(t), 'P')) for t in others}
            up = 'S' if targets & {'S', 'SP', 'SS', 'SE'} else 'H' if targets & {'H', 'N'} else cls[n]
            if up != cls[n]:
                cls[n], changed = up, True
    for n in found:
        if level.name(n) in BOTH_INSIDE or cls[n] in ('S', 'H') and shuts_behind(level, n[:-1], level.entity(n)):
            cls[n] = 'B'
    for n in ways.own(getattr(level.comps, 'title', ''), level):
        cls[n] = 'P'
    return {n: (cls[n], sorted(found[n][0])) for n in found}

def apply(comps, paths, rows, host_scenes, where=scripted):
    """Class the rows of generate.build that nothing else classed, of the scripts `where` names."""
    level = beats.Level(comps, paths, {(r['leaf'], r['parent']): r['cls'] for r in rows}, host_scenes)
    level.through_animations = False
    found = {level.pair(node): cls for node, (cls, _) in classes(level, where).items()}
    # A box that takes only the player who walks in (holds.py ALONE): the host decides it for both players.
    for path, cid in level.where.items():
        for e in comps[cid]['ents'].values():
            node = path + (e['id'],)
            if e['type'] == 'PlayerTriggerBox' and '/'.join(level.name(node).split('/')[-2:]) + '.on_entered' in holds.ALONE:
                found[level.pair(node)] = 'S'
    for pair, (cls, name) in SHARED_SCENES.items():
        assert found.get(pair, cls) == cls, f'{name} is class {found[pair]}: only one of the two players would get it'
    # A sum of boxes tells its filter of an exit too, and the first player to leave must not undo what holds for the other.
    exits = set()
    for path, cid in level.where.items():
        for e in comps[cid]['ents'].values():
            if e['type'] == 'Box' and e['variant'] == 'FUNCTION':
                node = path + (e['id'],)
                if any(summed and (level.resolve(t)[1] or {}).get('type') == 'TriggerVolumeFilter' and 'on_event_exited' in level.outputs(level.resolve(t)[0])
                       for o in level.outputs(node) for t, _, summed in heard(level, node, o)):
                    exits.add(level.pair(node))
    for r in rows:
        if r['cls'] == 'native':
            r['cls'] = found.get((r['leaf'], r['parent']), 'native')
            r['paired'] = r['paired'] or r['cls'] != 'native' and (r['leaf'], r['parent']) in exits
        if (r['leaf'], r['parent']) in together.SCENES:     # its output is a beat for both; the box is whoever's walks in
            r['cls'], r['paired'] = 'P', False


def score(verbose):
    import generate as g
    comps = g.load(g.EXPORT)
    paths = g.instance_paths(comps)
    truth = {(r['leaf'], r['parent']): r for r in g.build(comps)}
    blind = {(r['leaf'], r['parent']): r['cls'] for r in g.build(comps, reference=False)}
    scenes = {(s['leaf'], s['parent']) for s in g.build_scenes(comps) if s.get('host')}
    level = beats.Level(comps, paths, blind, scenes)
    level.through_animations = False
    table, rows = collections.Counter(), []
    for node, (got, cats) in classes(level).items():
        home = comps[level.where[node[:-1]]]
        if level.where[node[:-1]] != g.M07 and g.short(home['name']) != 'ENVIRONMENT_Comms':
            continue
        want = truth[level.pair(node)]['cls']
        table[g.short(home['name']), want, got] += 1
        rows.append((g.short(home['name']), level.entity(node)['name'], want, got, cats))
    for (where, want, got), n in sorted(table.items()):
        print(f'{where:20} hand {want:7} rule {got:7} {n}')
    if verbose:
        for r in sorted(rows):
            if r[2] != r[3]:
                print(*r)


if __name__ == '__main__':
    score('--verbose' in sys.argv)