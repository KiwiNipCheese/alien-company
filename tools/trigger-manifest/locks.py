"""What shuts a way behind the first player for good (generate.py): every lock, forced close, switched off lift or barrier that a box or a beat of both
players sets off and that nothing in the same mission takes back. Retail has one player, who is always on the right side of it. With two, the one who
is late stands outside for the rest of the mission, and a player who goes down inside stands up beside the partner outside.

Each such place needs one of these, or the generation ends:
  together.SCENES   the one who is late is brought along, and whoever stands in front of it later is set down behind it
  class B           the box waits for both (volumes.py shuts_behind, BOTH_INSIDE)
  ways.GATES        the box waits until nobody stands behind the door any more; ways.OWN: each game shuts its own way behind its own player
  together.SHUTS    left as it is, with the reason"""
import collections
import re

import beats
import together
import ways

SHUT = {'force_close', 'lock_door', 'switch_off_lift', 'emergency_close'}
CLOSE = {'close', 'Close', 'request_close'}       # of a composite with a door in it: by these the tram cars and the penthouse lift's door shut, which nobody had looked at for a while
OPEN = {'force_open', 'unlock_door', 'request_open', 'switch_on', 'switch_on_lift', 'open', 'restore'}
BARRIER = {'CollisionBarrier'}
NOBODY = re.compile(r'LevelLoaded|CheckpointRestored|proxy_enabled|debug|SHORTCUT|dbg|StartMission|for_testing', re.I)      # what sets a level up, or no player ever does


def mission(level, node):
    """The mission's script a node stands in, or None: a section, which every mission of the level shares."""
    for k in range(len(node) - 1, 0, -1):
        if level.definition(level.entity(node[:k])).startswith('SCRIPT_'):
            return node[:k]
    return None


def has_door(level, func, seen=()):
    """Whether the composite is a door or holds one."""
    if func not in level.comps or func in seen:
        return False
    if not hasattr(level, 'doors'):
        level.doors = {}
    if func not in level.doors:
        level.doors[func] = any(e['type'] == 'Door' or has_door(level, e['func'], seen + (func,)) for e in level.comps[func]['ents'].values() if e['variant'] == 'FUNCTION')
    return level.doors[func]


def kind(level, node, method):
    """'shut' or 'open' for a door, a lift or a barrier; None: neither."""
    node, e = level.resolve(node)
    if e is None:
        return None
    if e['type'] in BARRIER:
        return {'enable': 'shut', 'close': 'shut', 'disable': 'open', 'open': 'open'}.get(method)
    return 'shut' if method in SHUT or method in CLOSE and has_door(level, e['func']) else 'open' if method in OPEN and e['func'] in level.comps else None


def openers(level):
    """{thing: [(mission or None, who opens it)]}"""
    out = collections.defaultdict(list)
    for path, cid in level.where.items():
        for e in level.comps[cid]['ents'].values():
            node = path + (e['id'],)
            for o, t, m in e['links']:
                if kind(level, path + (t,), m) == 'open' and not NOBODY.search(e['name'] + '.' + o):
                    out[level.resolve(path + (t,))[0]].append((mission(level, node), e['name'] + '.' + o))
    return out


def find(level, volumes, rows):
    """{(source name, thing name.method): (source node, output, thing)} of what shuts for good. volumes: {node: (class, starts)}; rows: beats.build's."""
    opened, found = openers(level), {}
    sources = [(n, starts) for n, (cls, starts) in volumes.items() if cls in ('S', 'H', 'SE', 'SS', 'SP')]
    sources += [(r['node'], [(r['node'], r['output'])]) for r in rows if r['cls'] in ('Shared', 'Taken', 'Host') and r['family'] != 'exit']
    for node, starts in sources:
        at = mission(level, node)
        for n, o in starts:
            hits = [h for hs in beats.walk(level, n, o, through_state=False).values() for h in hs]
            again = {level.resolve(t)[0] for t, m in hits if kind(level, t, m) == 'open'}
            for t, m in hits:
                if kind(level, t, m) != 'shut':
                    continue
                thing = level.resolve(t)[0]
                if thing in again:
                    continue                              # by itself, in the same breath: a wait
                where = at or mission(level, t)
                back = sorted({by for x, by in opened.get(thing, ()) if x is None or where is None or x == where})
                found[level.name(node) + '.' + o, level.name(thing) + '.' + m] = (node, o, thing, back)
    return found


def check(name, level, volume_rows, rows):
    """The places of one level as lines for the catalog (what opens each again); ends the generation where nothing does and nobody has decided it."""
    import volumes
    cls = {(r['leaf'], r['parent']): r['cls'] for r in volume_rows}
    boxes = {}
    for path, cid in level.where.items():
        for e in level.comps[cid]['ents'].values():
            if e['type'] in level.g.VOLUMES and e['variant'] == 'FUNCTION':
                starts = volumes.starts(level, path, e)
                boxes[path + (e['id'],)] = cls.get(level.pair(path + (e['id'],)), 'native'), starts if starts and starts != volumes.AREA else []
    notes, undecided, known = [], [], {k for k in together.SHUTS if k.startswith(name + ':')}
    for (source, thing), (node, output, _, back) in sorted(find(level, boxes, rows).items()):
        if level.pair(node) in together.SCENES:
            continue
        key = f'{name}:{source}>{thing}'
        if f'{name}:{source}' in ways.GATES:
            notes.append(f'{source} shuts {thing}, once nobody stands behind it any more (ways.py)')
            continue
        if back:
            notes.append(f'{source} shuts {thing}; opened again by {", ".join(back[:4])}')
        elif key in together.SHUTS:
            known.discard(key)
            notes.append(f'{source} shuts {thing} for good: {together.SHUTS[key]}')
        else:
            undecided.append(key)
    if undecided:
        raise SystemExit(f'{name}: {len(undecided)} way(s) that shut for good behind the first player, and nobody has said what the second one does (together.py SCENES or SHUTS, '
                         'volumes.py BOTH_INSIDE):\n  ' + '\n  '.join(undecided))
    known = {k for k in known if together.SHUTS[k] != together.PENDING}
    assert not known, f'{name}: together.SHUTS names what is not there: {sorted(known)}'
    return notes
