"""Ways that shut as soon as one player is through (src/game/way_waits.h, [net] way_waits): the box that shuts them is held back while the other player is still
on the wrong side, and gets its event when nobody is. Nobody is carried anywhere, and nothing of the story hangs on these boxes, so there is no time limit: a way
that stays open harms nobody. A partner who goes away, is set down elsewhere or comes back beside this player is on the wrong side no longer.

  CARS   the tram car (AYZ\\Doors\\Suicide_Barriers, 25 in 8 levels, all of one script): its Box_1 is told that "the player" has left, and the car that brought him shuts its
         doors and drives off (send_train_away_on_exit). With two, the first one out shut the other in (live, HAB_SHOPPINGCENTRE: the ride with the trauma kit). In
         each game for itself: the car's own script runs in both, and its doors follow the host's.
  GATES  a box of a mission that shuts a door behind the first one through: (box, output) -> the place behind the door, (min x, y, z, max x, y, z), and the height above
         which everything of the level lies behind it, or None. The host decides.
  OWN    boxes that raise a wall behind whoever walks in, in that player's own game only (trigger class P), as the other walls of the same level do.

Found by locks.py, which asks for a word on every way that shuts for good."""
import collections

Way = collections.namedtuple('Way', 'name leaf parent car centre axis half above')
NOWHERE = 1e9
CAR, CAR_BOX = 'AYZ\\Doors\\Suicide_Barriers', 'Box_1'
REACTOR = (45.9, -10.0, -24.0, 82.0, -1.6, 4.0)            # SOLACE: the reactor behind Door_sceneblocker; the corridors above it lie at y -0.6 and more
LIFT = (-33.1, -24.0, -29.9, -29.3, -17.5, -26.3)          # HAB_CORPORATEPENT: the lift that comes down 1.5 m too low, for good; the way out of it is the climb prompt that this box switches off.
# Whoever is still at the top (y 32) calls the car and comes the same way later (lift_ways_penthouse)
SUITS = (-90.0, 18.0, -90.0, -72.6, 26.0, -66.0)            # HAB_AIRPORT, mission 11: the airlock both arrive in; the door out of it shuts for good behind the first one, 4 m on
GATES = {'SOLACE:ENVIRONMENT_Solace_1/First_Explosion_Exit.on_entered': (REACTOR, None),
         'HAB_AIRPORT:M16_Part_01_1/[M16]SpaceSuitChange_Trigger.on_entered': (SUITS, None),
         'HAB_CORPORATEPENT:ENVIRONMENT_CorporatePent_1/PlayerTriggerBox_38.on_entered': (LIFT, 10.0)}
OWN = {
    'SOLACE:ENVIRONMENT_Solace_1/PlayerTriggerBox_6.on_entered>CollisionBarrier_1.enable':
        'an invisible wall and a burning pipe 2 m behind the first player, never taken away: each game raises its own when its own player is past it',
    'SOLACE:ENVIRONMENT_Solace_1/PlayerTriggerBox_4.on_entered>FX_Steam_Gradual_Explosion_2.Start_Steam_Gradual_Explosion':
        'a burning pipe in the side passage 8 s later, like the ten others of the escape'}


def _key(name, level, node, output):
    return f'{name}:{level.name(node)}.{output}'


def own(name, level):
    """{node} of the boxes of OWN in this level; each must still do what it is listed for."""
    out = set()
    for key in OWN:
        box, does = key.split('>')
        if not key.startswith(name + ':'):
            continue
        thing, pin = does.rsplit('.', 1)
        found = [n for n, o in _outputs(level, 'PlayerTriggerBox') if _key(name, level, n, o) == box and
                 any(level.name(level.resolve(t)[0]).split('/')[-1] == thing and m == pin for t, m in level.links(n, o))]
        assert len(found) == 1, (key, len(found))
        out.add(found[0])
    return out


def _outputs(level, kind):
    for path, cid in level.where.items():
        for e in level.comps[cid]['ents'].values():
            if e['type'] == kind and e['variant'] == 'FUNCTION':
                for o in level.outputs(path + (e['id'],)):
                    yield path + (e['id'],), o


def _car(level, node):
    """The box tells the car's script of a player who leaves, and that shuts the doors and sends it away."""
    import volumes
    path, seen, todo = node[:-1], set(), [(n, o) for n, o in volumes.starts(level, node[:-1], level.entity(node)) if o == 'on_event_exited']
    met = set()
    while todo:
        at = todo.pop()
        if at in seen:
            continue
        seen.add(at)
        for t, m in level.links(*at):
            r, e = level.resolve(t)
            if e is not None and len(r) == len(path) + 1:
                met.add((e['name'], m))
                if e['type'] and (e['type'].startswith('Logic') or e['type'].startswith('Integer')):
                    todo += [(r, o) for o in level.outputs(r)]
    return {('Train_doors_1', 'close'), ('Door_Package_1', 'Close'), ('send_train_away_on_exit', 'set_false')} <= met


def build(name, comps, paths, level):
    """The ways of one level, sorted by (leaf, parent)."""
    rows = []
    for cid, ps in paths.items():
        if comps[cid]['name'].replace('/', '\\') != CAR:
            continue
        box = next(e for e in comps[cid]['ents'].values() if e['name'] == CAR_BOX and e['type'] == 'Box' and e['variant'] == 'FUNCTION')
        half = level.g.vector(box['params']['half_dimensions'])
        for p in ps:
            node = tuple(x[1] for x in p) + (box['id'],)
            assert _car(level, node), (level.name(node), 'does not send the car away')
            assert not level.redirects.get(node), (level.name(node), 'is changed from outside')
            m = level.g.world(comps, p, box['id'])
            assert abs(m[1][1] - 1) < 1e-3 and abs(m[0][1]) < 1e-3, (level.name(node), 'is not upright')
            rows.append(Way(level.name(node[:-1]) + '/' + CAR_BOX, *level.pair(node), True, m[3][:3], (m[0][0], m[0][2]), half, NOWHERE))
    wanted = {k for k in GATES if k.startswith(name + ':')}
    for node, output in _outputs(level, 'PlayerTriggerBox') if wanted else ():
        key = _key(name, level, node, output)
        if key in wanted:
            wanted.discard(key)
            place, above = GATES[key]
            lo, hi = place[:3], place[3:]
            rows.append(Way(level.name(node), *level.pair(node), False, [(a + b) / 2 for a, b in zip(lo, hi)], (1.0, 0.0), [(b - a) / 2 for a, b in zip(lo, hi)], NOWHERE if above is None else above))
    assert not wanted, f'ways.GATES names what is not there: {sorted(wanted)}'
    return sorted(rows, key=lambda r: (r.leaf, r.parent))


def emit(levels, sources, level_tables):
    def row(r):
        v = lambda xs: '{' + ','.join('%.3ff' % (x + 0.0) for x in xs) + '}'
        return f'    {{0x{r.leaf:08X}u,0x{r.parent:08X}u,{"true" if r.car else "false"},{v(r.centre)},{v(r.axis)},{v(r.half)},{r.above:.1f}f,"{r.name}"}},'
    out = ['#pragma once', '#include <cstdint>', '// Generated by tools/trigger-manifest/generate.py (ways.py) from each session level\'s CATHODE export:'] + sources(levels) + [
        '// Ways that shut as soon as one player is through: the box (leaf, instance hash) that shuts them, and the place (centre, the direction of its first axis in x and z,',
        '// half sizes; and all above a height) in which nobody may stand then. car: a tram car, held is the box\'s exit, in each game for itself; else the entry of a mission\'s box, by the host.',
        '// Used by src/game/way_waits.h. Do not edit.',
        'namespace aimp::way_catalog {',
        'struct Row { uint32_t leaf, parent; bool car; float centre[3], axis[2], half[3], above; const char* name; };']
    out += level_tables(levels, 'ways', 'Row', 'Rows', row)
    return '\n'.join(out + ['}  // namespace aimp::way_catalog', ''])
