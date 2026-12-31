"""Which steps of a player's own doing take that player's body, view or controls (beats.py; src/game/beat_policy.h Holds).

The rule: a button or a device only ever moves the player who uses it. A beat fires the device's output on both
machines, and what hangs behind it may play an animation on "the player", put its weapon away, lock its controls or take its camera.
On the machine whose player did nothing those steps are left out, and everything else behind them still runs: the device's own state
and look, sounds, doors, objectives, speech.

A hold is one output of the level (an entity's script pair and the output's key) that has a link to such a step. Once the other
player's beat runs here, that output is dropped the next time it fires and the hold's steps run instead: its links that take nobody,
and what the level hangs on the END of the steps left out (the record unit turns when the hand is off the button). The level's own
gates, latches and delays before it run as ever, so an output that never fires costs nothing.

  always   the output begins something with the player: it is held whatever this player does.
  busy     it only ends something (a terminal closing, a minigame's way out): this machine's player keeps it while it is in such a
           device itself, or it would stay locked in there.

A CAGEAnimation (a scene) binds "the player" as one of its tracks (scene_tracks.json; bodies.py): its pair is listed (key 0) and
scene_relay.cpp lets the partner's copy play that track here. bodies.check() ends the generation when a beat leaves out steps for the other player
and a scene, or a step, still takes that player's body.

BOTH: devices that still take both, each with its reason. ALONE: story volumes that take only the player who walks in."""
import collections
import re

import bodies
import together

# By '<parent>/<entity>.<output>' or the archetype's last name.
BOTH = {
    'SuitCupboard': 'one level has one Ripley: a suit is put on (or taken off) for both (game/player_swap.h)',
    'ENVIRONMENT_Solace_1/Use_1.used': "the black box: one long scene with Marlow (PATCHED_SCENE, a host scene) that begins and ends in the console's chair",
    'M21_Pt01/Use_9.used': 'the way through the broken pipe room, and its prompt works once: alone, the other could never follow',
    'M21_Pt01/Use_10.used': 'the second half of that way', 'M21_Pt01/Use_11.used': 'the jump that ends its first half',
    'M21_Pt01/Use_12.used': 'the jump that ends it',
    'M13_Pt01/LV426_Explosive_RockFormation2.charges_set': 'both hold a detonator from here on: a partner who leaves with the only one would end the way for the other',
    'M13_Pt01/LV426_Explosive_RockFormation2.explosion_triggered': "it puts the other player's detonator away too",
    'M25_Pt03_1/Use_3.used': 'the reactor purge: one long story scene (34 s, the nest wakes up), and it ends for both with its own animation',
    'M13_Pt02/USE_UseWinch.used': 'the only way down into the egg chamber, and the zones above are given up behind it'}
# The hacking tool that breaks in Ripley's hand (TECH_HUB): a box, no button, but it is the one who picks it up. The bridge that breaks
# before the feet of whoever comes first (LV-426): only that one falls over. (The explosion of mission 14.2 is a moment: moments.py.)
ALONE = ('M06_Pt02/pt_StartHackToolPickup.on_entered', 'M13_Pt01/PTB_StartRockfall.on_entered')
# Steps of such a box that the other player's machine leaves out as well. The bridge: half a second after the fall it is taken away, and whoever comes
# second stood before the gap for good (both ends of it). It stays in that player's own game.
NOT_THERE = {'M13_Pt01/PTB_StartRockfall.on_entered': ('DELAY_LookForward_1.trigger',)}

# Outputs that wait for a player, not for the step that enabled them.
WAITS = {'UI_Icon', 'PlayerTriggerBox', 'PlayerUseTriggerBox', 'Box', 'CompoundVolume', 'TriggerVolumeFilter', 'TriggerCameraViewCone', 'TriggerViewCone',
         'TriggerCameraVolume', 'MonitorActionMap', 'MonitorPadInput', 'Minigames', 'ButtonMashPrompt', 'TerminalContent', 'ZoneLoaded',
         'GlobalEventMonitor', 'CheckpointRestoredNotify', 'PlayerCameraMonitor', 'Player_Sensor', 'MotionTrackerMonitor', 'PlayerDeathCounter',
         'AchievementMonitor', 'AccessTerminal'}
# Parts of a level with rules of their own: what happens in there is the business of whoever is in there.
APART = re.compile(r'vent|Vent|Door|Iris|SuitCupboard|Fire_Volume|shared_fire|ReactionBurn|Suicide_Barriers|Electrocution|adder|Hiding|KeyPad|Hacking')
MOVES = {'CMD_PlayAnimation', 'CMD_GoTo', 'CMD_Idle', 'CMD_Follow', 'CMD_LaunchMeleeAttack', 'CMD_ForceMeleeAttack', 'CMD_AimAt'}
ATTACH = {'CharacterAttachmentNode', 'MultipleCharacterAttachmentNode'}
NOT_TRUE, NOT_FALSE = re.compile('(set_to|on|been_set)_false'), re.compile('(set_to|on|been_set)_true')
ENDS = {'CMD_PlayAnimation': {'apply_start': ('start_applied', 'command_started', 'finished', 'succeeded'), 'apply_stop': ('stop_applied',)},
        'CMD_HolsterWeapon': {'apply_start': ('start_applied', 'command_started', 'success', 'finished')},
        'Interaction': {'start_interaction': ('interaction_started',), 'stop_interaction': ('interaction_stopped',),
                        'disallow_interrupt': ('interrupt_disallowed',), 'allow_interrupt': ('interrupt_allowed',)},
        'ButtonMashPrompt': {'trigger': ('triggered',)}}


class Holds:
    def __init__(self, level, told=()):
        """told: outputs of the player's own scene that are beats themselves (beats.SCENES): what hangs on them comes with that beat, at its time."""
        self.level, self.told, self.monitors = level, set(told), collections.defaultdict(list)
        for path, cid in level.where.items():
            for e in level.comps[cid]['ents'].values():
                if e['type'] == 'GlobalEventMonitor' and e['variant'] == 'FUNCTION' and e['params'].get('EventName'):
                    self.monitors[e['params']['EventName'][1]].append(path + (e['id'],))

    def has_player(self, node):
        """A scene with the player on one of its character tracks."""
        return len(node) > 1 and (self.level.where.get(node[:-1]), node[-1]) in self.level.comps.players

    def reads_player(self, node, e, pin):
        """The data pin of e is fed by VariableThePlayer, here or through the composite's own pin."""
        level = self.level
        ents = level.comps[level.where[node[:-1]]]['ents']
        for sp, t, _ in e['links']:
            if sp != pin or t not in ents:
                continue
            if ents[t]['type'] == 'VariableThePlayer':
                return True
            if ents[t]['variant'] == 'VARIABLE' and len(node) > 1:
                up = level.entity(node[:-1])
                if up and self.reads_player(node[:-1], dict(up), ents[t]['name']):
                    return True
        return False

    def body(self, node, e, method, bound):
        """'take': this step begins something with the player's body, view or controls; 'own': it belongs to such a thing; None."""
        level, kind = self.level, e['type']
        if e['func'] in level.comps:
            if '\\Cameras\\' in level.definition(e).replace('/', '\\'):
                return 'take' if method.lower().startswith('start') else 'own'
            if bound and level.definition(e).split('\\')[-1] == 'Health_Damage_Death':      # the fall's own blow: not for who did not fall
                return 'own'
            return None
        if kind is None:
            return None
        if kind == 'CMD_HolsterWeapon':
            if not bound:
                return None
            hides = e['params'].get('should_holster', ('', 'True'))[1]
            return 'take' if method == 'apply_start' and str(hides) == 'True' else 'own'
        if kind.startswith(('CMD_', 'CHR_')):
            return ('take' if kind in MOVES and method == 'apply_start' else 'own') if bound else None
        if kind == 'Interaction':
            return 'take' if method == 'start_interaction' else 'own'
        if kind in ('CameraResource',):
            return 'take' if method == 'activate_camera' else 'own'
        if kind == 'ButtonMashPrompt':
            return 'take' if method == 'trigger' else 'own'
        if kind in ('Force_UI_Visibility', 'BoneAttachedCamera', 'FixedCamera', 'ControllableRange', 'TogglePlayerTorch'):
            return 'own'
        if kind == 'Torch_Control':
            return 'own' if self.reads_player(node, e, 'character') else None
        return None

    def ends(self, node, e, method):
        """The outputs of a step left out that say it is done."""
        kind = e['type']
        if kind == 'Force_UI_Visibility':
            return (method + 'ed',)
        if kind == 'CMD_Idle' and method == 'apply_start' and e['params'].get('duration'):
            return ('start_applied', 'command_started', 'finished')
        return ENDS.get(kind, {}).get(method, ())

    def begins_use(self, node, e, method, bound):
        """A step that begins a use: its whole chain is held whatever this machine's player does."""
        return self.body(node, e, method, bound) == 'take' and (e['type'] not in MOVES or e['type'] == 'CMD_Idle')

    def events(self, node, e, method, bound):
        """[(node, output, bound)] that follow `method` arriving at a step that runs."""
        level = self.level
        if e['variant'] == 'VARIABLE':                       # an output pin of the composite
            return [(node[:-1], e['name'], bound)] if len(node) > 1 else []
        if e['func'] in level.comps:
            import beats
            # The wall panel a lift is repaired at is no lift: its press moves its user's body (until 0.10.38 the other player was taken into the scene with it).
            if APART.search(level.definition(e).split('\\')[-1]) or level.definition(e).split('\\')[-1] != 'Wall_L_Lift' and beats.category(level, node, method)[0] in ('door', 'lift', 'npc', 'exit', 'movie'):
                return []
            return [(node + (x['id'],), method, bound) for x in level.comps[e['func']]['ents'].values() if x['variant'] == 'VARIABLE' and x['name'] == method]
        kind = e['type']
        if kind == 'AccessTerminal' and method == 'cancel':
            return [(node, 'closed', bound), (node, 'cancelled', bound)]
        if kind in WAITS or method in ('reset', 'purge', 'abort'):
            return []
        if kind == 'Zone':
            return [(node, 'on_loaded', bound)] if method == 'request_load' else []
        if kind == 'GlobalEvent':
            name = e['params'].get('EventName')
            value = e['params'].get('EventValue', ('', '1'))[1]
            return [(m, f'Event_{value}', False) for m in self.monitors.get(name[1] if name else None, ())] + [(node, o, bound) for o in level.outputs(node)]
        if kind and kind.startswith(('CMD_', 'NPC_', 'CHR_')) and not bound:
            return []
        if kind == 'TriggerBindCharacter':
            return [(node, 'bound_trigger', self.reads_player(node, e, 'characters'))]
        if kind and kind.startswith('TriggerBind'):
            return []
        outputs = level.outputs(node)
        if kind in ('VariableBool', 'LogicSwitch', 'SetBool') and method in ('set_true', 'set_false'):
            outputs = [o for o in outputs if not (NOT_TRUE if method == 'set_true' else NOT_FALSE).fullmatch(o)]
        return [(node, o, bound) for o in outputs]

    def targets(self, node, output):
        """[(node, method, entity)] of an output's links, each the entity it stands for."""
        out = []
        for t, m in self.level.links(node, output):
            r, e = self.level.resolve(t)
            if e is not None:
                out.append((t, r, m, e))
        return out

    def step_node(self, t, r):
        """A proxy is an entity of its own (proxy_enable is its pin); an alias is only another name."""
        raw = self.level.entity(t)
        return t if raw is not None and raw['variant'] == 'PROXY' else r

    def subject_only(self, node, method, seen=None):
        """What `method` leads to under the player's own subject: (asks something of the player, does something else)."""
        seen = set() if seen is None else seen
        asks = other = False
        r, e = self.level.resolve(node)
        todo = [x for n, o, _ in (self.events(r, e, method, True) if e else ()) for x in self.targets(n, o)]
        while todo:
            t, r2, m, x = todo.pop()
            if (r2, m) in seen:
                continue
            seen.add((r2, m))
            if self.body(r2, x, m, True):
                asks = True
                todo += [y for o in self.ends(r2, x, m) for y in self.targets(r2, o)]
            elif x['type'] in ('LogicGate', 'TriggerSimple', 'LogicOnce', 'LogicDelay', 'TriggerObjectsFilter', 'TriggerDelay') or x['variant'] == 'VARIABLE':
                todo += [y for n, o, _ in self.events(r2, x, m, True) for y in self.targets(n, o)]
            else:
                other = True
        return asks, other

    def after(self, target, bound, steps, flags, seen):
        """Adds to `steps` what runs in place of one link of a held output."""
        t, r, m, e = target
        if (r, m) in seen:
            return
        seen.add((r, m))
        if self.body(r, e, m, bound):
            flags['always'] = flags['always'] or self.begins_use(r, e, m, bound)
            for o in self.ends(r, e, m) if not self.told else [o for o in self.ends(r, e, m) if (r, o) not in self.told]:
                for x in self.targets(r, o):
                    self.after(x, bound, steps, flags, seen)
            return
        if bound and e['type'] != 'TriggerBindCharacter':      # what asks nothing but the player is left out with it
            asks, other = self.subject_only(r, m)
            if asks and not other:
                return
            if asks:
                flags['mixed'].append(self.level.name(r) + '.' + m)
        if e['variant'] == 'VARIABLE':                        # an output pin of the device: fired as the device's own output
            if len(r) > 1 and self.level.links(r[:-1], e['name']):
                steps.append((r[:-1], e['name'], True))
            return
        steps.append((self.step_node(t, r), m, False))

    def ending(self, target, bound, seen):
        """A link that ends a use: it stops an animation, draws the weapon again, gives the controls or the view back."""
        _, r, m, e = target
        if (r, m) in seen or not self.body(r, e, m, bound):
            return False
        seen.add((r, m))
        if m.endswith(('_stop', '_finish')) or m.lower().startswith('stop') or m == 'allow_interrupt' or e['type'] == 'CMD_HolsterWeapon' and self.body(r, e, m, bound) == 'own':
            return True
        return any(self.ending(x, bound, seen) for o in self.ends(r, e, m) for x in self.targets(r, o))

    def of(self, starts):
        """(holds, scenes) behind the events `starts` [(node, output)]: holds {(node, output): (always, steps, left out)} with steps
        [(node, pin, whether it is an output of the node)], scenes {node: [the VariableThePlayers its props are hung on]}."""
        level, held, scenes, begun = self.level, {}, [], set()
        for final in (False, True):                           # first which things are begun at all, then every output that touches them
            held, scenes = {}, []
            instances = {x[:-1] for x in begun if len(x) > 3}  # a device's own composite; a mission's script is no device
            todo, seen = collections.deque((n, o, False) for n, o in starts), set()
            while todo and len(seen) < 20000:
                n, o, bound = todo.popleft()
                if (n, o, bound) in seen:
                    continue
                seen.add((n, o, bound))
                links = self.targets(n, o)
                touched, always, take = [], False, False
                for t, r, m, e in links:
                    what = self.body(r, e, m, bound)
                    if self.begins_use(r, e, m, bound):
                        begun.add(r)
                    # 'lost': behind a step that ran in place of one bound to the player, a command has no player to go to
                    mine = bool(what) and (r in begun or r[:-1] in instances)
                    if what == 'take' or mine or (what and bound == 'lost' and e['type'].startswith(('CMD_', 'CHR_'))):
                        touched.append((r, m))
                        always, take = always or mine, take or what == 'take'
                    if e['type'] == 'CAGEAnimation' and m == 'start' and r not in scenes:
                        scenes.append(r)
                if touched:
                    steps, flags, met = [], {'always': False, 'mixed': []}, set()
                    for x in links:
                        self.after(x, bound, steps, flags, met)
                    steps = list(dict.fromkeys(steps))
                    always = always or flags['always'] or take and not any(self.ending(x, bound, set()) for x in links)
                    held[n, o] = (always, steps, touched)
                    bound = 'lost' if bound else False
                    todo.extend((r, m, bound) for r, m, fires in steps if fires)
                    follow = [(r, m, level.entity(r)) for r, m, fires in steps if not fires]
                else:
                    follow = [(t, m, e) for t, r, m, e in links]
                for t, m, e in follow:
                    raw = level.entity(t)
                    if raw is not None and raw['variant'] == 'PROXY' and m in ('proxy_enable', 'proxy_disable'):
                        continue
                    r, e = level.resolve(t)
                    if e is not None:
                        todo.extend(self.events(r, e, m, bound))
        return held, {x: self.props(x) for x in scenes if self.has_player(x) or any(n == x for n, _ in held)}

    def behind(self, starts):
        """{category (beats.category): [name.method]} of what the events `starts` lead to when the player's own body is left out: everything
        beside it, and what hangs on the end of its steps. 'body': the steps left out."""
        import beats
        level, found = self.level, collections.defaultdict(list)
        todo, seen = collections.deque((n, o, False) for n, o in starts), set()
        while todo and len(seen) < 20000:
            n, o, bound = at = todo.popleft()
            if at in seen:
                continue
            seen.add(at)
            for t, r, m, e in self.targets(n, o):
                if self.body(r, e, m, bound):
                    found['body'].append(level.name(r) + '.' + m)
                    todo.extend((r, x, bound) for x in self.ends(r, e, m))
                    continue
                found[beats.category(level, t, m)[0]].append(level.name(r) + '.' + m)
                if level.entity(t)['variant'] != 'PROXY' or m not in ('proxy_enable', 'proxy_disable'):
                    todo.extend(self.events(r, e, m, bound))
        return found

    def props(self, scene):
        """The VariableThePlayers that say in whose hand the scene's props are: the hand is the one of the player in the scene."""
        out = []
        for o in self.level.outputs(scene):
            for _, r, _, e in self.targets(scene, o):
                if e['type'] in ATTACH:
                    for pin, t, _ in e['links']:
                        x = self.level.entity(r[:-1] + (t,))
                        if pin.startswith('character') and x is not None and x['type'] == 'VariableThePlayer' and r[:-1] + (t,) not in out:
                            out.append(r[:-1] + (t,))
        return out


def both(level, node, output):
    """Why a device still takes both players (BOTH), or None."""
    why = BOTH.get('/'.join(level.name(node).split('/')[-2:]) + '.' + output)
    for k in range(1, len(node) + 1):
        why = why or BOTH.get(level.definition(level.entity(node[:k])).split('\\')[-1])
    return why


def last(level, node):
    return level.name(node).split('/')[-1]


def flat(level, rules, starts, ids, without=()):
    """[{'pair', 'key', 'always', 'steps', 'text'}] of a beat, as beat_catalog.h lists them: its held outputs, then each scene that has the
    player (key 0) with the players of its props behind it (key 1)."""
    held, scenes = rules.of(starts)
    out, left = [], set(without)
    for (node, output), (always, steps, touched) in held.items():
        gone = [s for s in steps if f'{last(level, s[0])}.{s[1]}' in without]
        left -= {f'{last(level, r)}.{m}' for r, m, _ in gone}
        steps, touched = [s for s in steps if s not in gone], list(touched) + [(r, m) for r, m, _ in gone]
        out.append({'node': node, 'output': output, 'run': steps, 'pair': level.pair(node), 'key': ids[output], 'always': always, 'steps': [(level.pair(r), ids[m], fires) for r, m, fires in steps],
                    'text': f"{last(level, node)}.{output}" + ('' if always else ' (unless in it)') + ': without ' +
                            ', '.join(dict.fromkeys(f'{last(level, r)}.{m}' for r, m in touched)) +
                            '; still ' + (', '.join(f'{last(level, r)}.{m}' for r, m, _ in steps) or 'nothing')})
    assert not left, ('not among the steps', left)
    for scene, players in scenes.items():
        out.append({'node': scene, 'output': None, 'pair': level.pair(scene), 'key': 0, 'always': True, 'steps': [], 'text': f"scene {last(level, scene)}: the partner's copy plays it"})
        out += [{'node': p, 'output': None, 'pair': level.pair(p), 'key': 1, 'always': True, 'steps': [], 'text': ''} for p in players]
    return out


def npc_part(level, node):
    return any(level.definition(level.entity(node[:k])).split('\\')[-1].startswith('NPC_') for k in range(1, len(node)))


def apply(level, rows, ids, trigger_rows):
    """Fills r['holds'] of every beat a player causes, and returns the ALONE volumes: [{'pair', 'key', 'name', 'holds'}]."""
    import beats
    rules = Holds(level, [(r['node'], r['output']) for r in rows if '/'.join(r['name'].split('/')[-2:]) in beats.SCENES])
    walked = []
    for r in rows:
        r['holds'], r['both'], r['body'] = [], None, False
        if r['cls'] in ('skip', 'Host'):
            continue
        if r['family'] == 'exit':                              # named by exits.py: what carries or locks the player, and nothing instead
            r['holds'] = [{'node': n, 'output': o, 'run': [], 'pair': level.pair(n), 'key': ids[o], 'always': True, 'steps': [], 'text': f'{last(level, n)}.{o}: whoever pressed nothing stays as they are'}
                          for n, o in r['heldOuts']]
            continue
        starts = [] if r['cls'] == 'Taken' else [(r['node'], r['output'])]      # of a pickup the other machine runs the steps only
        extra = r['steps'] + ([(r['node'], r['close'])] if r['close'] else [])    # and what shuts the device there
        starts += [(n, o) for t, m in extra for n, o, _ in rules.events(*level.resolve(t), m, False)]
        found = flat(level, rules, starts, ids)
        r['body'] = any(h['key'] == 0 and rules.has_player(h['node']) for h in found)      # together.py: brought along whatever the option says
        if (r['node'], r['output']) in rules.told:                                  # the scene is the walker's whatever the other one is at
            found = [dict(h, always=True) for h in found]
        if r['cls'] == 'Shared' and level.pair(r['node']) in together.SCENES:     # a creature that the scene removes is no part of the player's
            found = [h for h in found if not npc_part(level, h['node'])]
            hurt = [h['text'] for h in found if 'Health_Damage_Death' in h['text'].split('; still ')[-1]]
            assert not hurt, ('who is left out of the scene is hurt by it', hurt)
            assert len(found) <= 16, (r['name'], len(found))                       # beat_relay.cpp keeps 32 at a time
        r['both'] = both(level, r['node'], r['output']) if found else None
        r['holds'] = [] if r['both'] else found
        walked.append(('/'.join(r['name'].split('/')[-2:]) + '.' + r['output'], starts, r['holds']))
    alone = []
    for path, cid in level.where.items():
        for e in level.comps[cid]['ents'].values():
            for output in ('on_entered',) if e['type'] == 'PlayerTriggerBox' and e['variant'] == 'FUNCTION' else ():
                name = '/'.join(level.name(path + (e['id'],)).split('/')[-2:]) + '.' + output
                if name in ALONE:
                    node = path + (e['id'],)
                    assert trigger_rows.get(level.pair(node)) in ('S', 'SE'), (name, 'the host does not decide this box for both players')
                    alone.append({'node': node, 'output': output, 'pair': level.pair(node), 'key': ids[output], 'name': level.name(node) + '.' + output,
                                  'holds': flat(level, rules, [(node, output)], ids, NOT_THERE.get(name, ()))})
    bodies.check(rules, walked, [(a['name'], [(a['node'], a['output'])], a['holds']) for a in alone])
    return alone
