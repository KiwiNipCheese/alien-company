"""Moments: what a level shows once when a player walks in, for both players at the same time (src/game/beat_relay.cpp Moments, [net] shared_moments).

Mission 14: both walked into the security post seconds apart, and each game blew it up by itself. A box
of class P is each player's own: an explosion, a quake or falling dust came twice, each time for one of them.

A moment is an output of a box that counts once. It is a beat of class Shared and begins at once for whoever walks in (as a scene of together.py does);
the other machine hears of it and plays it there and then, without that player's body, view and controls (holds.py). Nobody is carried anywhere. Its box
belongs to whoever walks in (trigger class P: the partner's copy never drives it), and it is spent for both.

  STORY  moments the mission goes on from (named, each with its reason): they come however far the other player is.
         told: what the walker's own scene says later (beats.SCENES), the row and the time after which the host runs its steps itself, should the
         walker's game never say it: it may be gone in the middle of the scene.
         seen: an output whose firing is the blast itself: both logs name the time.
         shuts: outputs that shut a room, with the room: they are left out while only one of the two is in it.
         loud: outputs with steps that fill the whole picture or the whole sound (a white screen for 5 s, the deaf ears of who is knocked down), those
         steps, and the room: a partner outside of it is spared them, everything else of the output runs.
  SEEN   all others, found by rule: a story box of class P that switches itself off and shakes the camera or blows something up, and does nothing
         else that could matter to a player elsewhere (harm()). They come only to a player who is near (beat_policy.h kSeenM); for one who is far off the box
         stays that player's own.
What shows something and is not shared is listed in beat_catalog.h with the reason: walls and fires that shut behind each player after a time of his own
(the pipes of the Solace: 8 s) must stay each player's own, or the second one is shut out."""
import collections
import re

Story = collections.namedtuple('Story', 'level output told seen shuts loud')
LOBBY = (-15.0, 14.0, -19.2, 13.2, 21.0, 2.8)              # TECH_HUB: the station's lobby and the security post, between its two shutters
STORY = {
    # The security post blows up in the face of whoever opens its door. He is thrown on his back in the doorway (one place, one body); the fire, the shutters,
    # the burning android and "extinguish the fire" are both players'.
    'M14_Pt02/TriggerExplosion': Story('TECH_HUB', 'on_entered',
        (('M14_Pt02/CMD_PlayAnimation_3.start_applied', 8000), ('M14_Pt02/CMD_PlayAnimation_1.finished', 40000)),
        'TransitStation_Section_1/ExplosionVFX.on_delay_finished',
        (('TransitStation_Section_1/CLOSE_SERVER_SHUTTERS.on_delay_finished', LOBBY),),
        # The white screen is a ramp of numbers that the picture's own settings read (FloatLinearInterpolateTimed_4 -> VariableFloat_2 -> BloomSettings_1).
        (('TransitStation_Section_1/ExplosionVFX.on_delay_finished', ('FloatLinearInterpolateTimed_4.start', 'FloatLinearInterpolateTimed_2.start'), LOBBY),
         ('TransitStation_Section_1/ExplosionVFX.triggered', ('FX_Corridor_Explosion_1.StartExplosion',), LOBBY),
         ('M14_Pt02/Explosion_Audio_Node.triggered', ('Explosion_KnockDown.trigger', 'Play_SCR_M14_Explosion_KnockOver.start'), LOBBY))),
}
# Boxes that would qualify and are left alone, by level or name, with the reason.
LEFT = {'ENG_TOWPLATFORM': "mission 18 is decided in together.py; its quakes are each player's own"}

BLOWS = re.compile(r'^(SystemicDamage\w*|FX_\w*Explosion\w*|VDU_(Destruction|Explosion)|FX_Dust_Vent_AlienMovement)$')
BEGINS = re.compile(r'^(Fire|Start|Trigger|trigger|start|activate_behavior)')
STOPS = re.compile(r'^(Stop|stop|disable|hide|Hide|reset|purge|abort|deactivate|apply_stop|cancel|request_unload|light_switch_off|lgt_\w*OFF)')
WALLS, HURTS = {'CollisionBarrier', 'NavMeshBarrier', 'NavMeshExclusionArea'}, {'CHR_TakeDamage', 'CMD_Die', 'CHR_SetHealth', 'DamageOverTime', 'CHR_DamageMonitor'}
SCREEN = {'BloomSettings', 'ColourSettings', 'FullScreenOverlay', 'FullScreenBlurSettings', 'DepthOfFieldSettings', 'DistortionSettings', 'SharpnessSettings', 'LowResFrameCapture', 'ScreenFadeOutToBlack',
          'ScreenFadeOutToWhite', 'ScreenFadeOutToBlackTimed', 'ScreenFadeOutToWhiteTimed', 'FlashScript', 'FilmGrainSettings', 'VignetteSettings', 'ChromaticAberrations'}
DOORS = re.compile(r'\\(Doors|Lifts)\\', re.I)


def deep(level, node, output, limit=8000):
    """[(node, entity, method, bound to the player)] of all an output leads to, inside the composites it reaches too."""
    import beats
    import holds
    todo, seen, met, out = collections.deque([(node, output, False)]), set(), set(), []
    while todo:
        n, o, bound = todo.popleft()
        if (n, o) in seen:
            continue
        seen.add((n, o))
        assert len(seen) < limit, (level.name(node), 'reaches too much')
        for t, method in level.links(n, o):
            r, e = level.resolve(t)
            if e is None:
                continue
            if (r, method) not in met:
                met.add((r, method))
                out.append((r, e, method, bound))
            raw = level.entity(t)
            if STOPS.search(method) or raw['variant'] == 'PROXY' and method.startswith('proxy_'):
                continue
            if e['variant'] == 'VARIABLE':
                todo.extend([(r[:-1], e['name'], bound)] if len(r) > 1 else [])
            elif e['func'] in level.comps:
                todo.extend((r + (x['id'],), method, bound) for x in level.comps[e['func']]['ents'].values() if x['variant'] == 'VARIABLE' and x['name'] == method)
            elif e['type'] not in holds.WAITS:
                b = bound or e['type'] == 'TriggerBindCharacter' and beats.binds_player(level.comps[level.where[r[:-1]]]['ents'], e)
                todo.extend((r, x, b) for x in level.outputs(r))
    return out


def shows(level, hits):
    """Whether it shakes the camera or blows something up."""
    return any((e['type'] == 'CameraShake' or BLOWS.match(level.definition(e).split('\\')[-1])) and BEGINS.match(m) for _, e, m, _ in hits)


def fills(level, node, depth=4):
    """The setting of the whole picture that reads the number 
ode holds, through other numbers, or None."""
    for r in level.gates_reading(node):
        e = level.entity(r)
        kind = e['type'] or ''
        if kind in SCREEN:
            return level.name(r)
        if depth and kind.startswith(('Float', 'VariableFloat', 'SetFloat')):
            found = fills(level, r, depth - 1)
            if found:
                return found
    return None


def harm(level, rules, node, hits):
    """Why the other player may not have it at the walker's time, or None."""
    for r, e, m, bound in hits:
        kind, name = e['type'] or '', level.definition(e)
        if r == node or e['variant'] == 'VARIABLE' or STOPS.search(m) and kind not in WALLS:
            continue
        what = f'{level.name(r)}.{m}'
        if kind in WALLS:
            return f'a wall shuts or opens a time after his own entry: {what}'
        if kind in HURTS:
            return f'it hurts: {what}'
        if kind in SCREEN or kind.startswith(('Float', 'VariableFloat', 'SetFloat')) and fills(level, r):
            return f'it fills the picture wherever one stands: {what}'
        if DOORS.search(name) and not name.split('\\')[-1].startswith('FX_'):
            return f'a door: {what}'
        if name.split('\\')[-1] == 'Fire_Volume' or m == 'Start_Collision':
            return f'a fire that shuts the way: {what}'
        if rules.body(r, e, m, bound) == 'take':
            return f'it takes the player: {what}'
        if kind in ('SpawnCharacter', 'DespawnCharacter', 'Convo', 'SwitchLevel', 'Checkpoint', 'MoviePlayer', 'Zone') or '\\NPCs\\' in name or kind.startswith(('NPC_', 'CMD_')):
            return f'more than a show: {what}'
    return None


def by_name(level, name):
    """[(node, output)] of '<parent>/<entity>.<output>'."""
    name, output = name.rsplit('.', 1)
    out = [path + (e['id'],) for path, cid in level.where.items() for e in level.comps[cid]['ents'].values()
           if e['variant'] == 'FUNCTION' and e['name'] == name.split('/')[-1] and '/'.join(level.name(path + (e['id'],)).split('/')[-2:]) == name and output in level.outputs(path + (e['id'],))]
    assert len(out) == 1, (name, len(out))
    return out[0], output


def is_story(level, node):
    return '/'.join(level.name(node).split('/')[-2:]) in STORY


def find(level, classes):
    """{node: the reason it stays each player's own, or None (a moment)} of the boxes of class P (`classes`: {pair: class}) that show something."""
    import volumes
    out, rules = {}, volumes.rules(level)
    for path, cid in level.where.items():
        if not volumes.scripted(level.comps[cid]['name']):
            continue
        for e in level.comps[cid]['ents'].values():
            node = path + (e['id'],)
            if e['type'] != 'PlayerTriggerBox' or e['variant'] != 'FUNCTION' or classes.get(level.pair(node)) != 'P' or 'on_entered' not in level.outputs(node):
                continue
            if is_story(level, node):
                out[node] = None
                continue
            hits = deep(level, node, 'on_entered')
            if not shows(level, hits):
                continue
            once = any(r == node and m == 'disable' for r, _, m, _ in hits)
            left = LEFT.get(getattr(level.comps, 'title', None)) or LEFT.get('/'.join(level.name(node).split('/')[-2:]))
            out[node] = left or ('it comes with every entry' if not once else harm(level, rules, node, hits))
    return out
