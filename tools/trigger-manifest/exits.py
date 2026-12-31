"""Level exits a player presses (beat_catalog.h class Exit; src/game/beat_relay.cpp, session_guards.cpp SessionGuardsTakeExit).

What ends a mission hangs on the press of its exit, not on the level change: a lift's Going_up / started_ascending, a train's
Player_is_leaving_on_train (24 of the campaign's mission ends). For a while a friend's press reached the host only as "take this
exit", and the host ran its own script from the arrival step on: the mission stayed open and both were sent back.

  press   the end of the panel's animation in a level-load lift, the use of a train's box. It runs natively where it is pressed. A
          friend's is told to the host, whose own lift or train then does the same (steps), once; the host's own is told to nobody: the
          change of level takes the friend along.
  steps   what the press does behind the presser's hand: outputs and pins of the device, never the hand itself (the partner's copy
          replays that animation here, and its outputs are muted).
  holds   what the device would do to "the player": carry it up with the car, lock it for the fade. Not to a host who pressed nothing.
  sign    the last step of the exit's script that ends a mission. When the host's own script does not come that far, that step is
          given to it (rest) before the change is made without it.

A mission that ends in a level change nobody presses (MissionComplete.finished -> SwitchLevel) has a sign and no press; but where the way
to it is a shuttle (SCI_HOSPITALLOWER, SOLACE), taking the shuttle is the press: `Used`, or `Finished` where the mission waits for that."""

PANEL = 'LiftNumbers_1'
SHUTTLE = '_AmbulanceShuttle_Animated'
SMALL, LARGE = 'Lift_logic', 'Lift_logic_Large'


def named(level, node, name, kind=None):
    """The one entity `name` inside the composite instance `node`."""
    found = [e for e in level.comps[level.entity(node)['func']]['ents'].values() if e['name'] == name and e['variant'] == 'FUNCTION' and kind in (None, e['type'])]
    assert len(found) == 1, (level.name(node), name, len(found))
    return node + (found[0]['id'],)


def says(level, node, *pins):
    """A pin of the instance as its level sets it: the outermost alias or proxy first, then itself, then the composite's own value."""
    e = level.entity(node)
    inside = {x['name']: x for x in level.comps[e['func']]['ents'].values() if x['variant'] == 'VARIABLE'}
    others = sorted((level.entity(n) for n in level.redirects.get(node, []) if level.entity(n)['variant'] == 'ALIAS'), key=lambda x: -len(x['alias']))
    for source in [x['params'] for x in others] + [e['params']] + [inside[p]['params'] for p in pins if p in inside]:
        for p in pins:
            if source.get(p) and source[p][1] not in ('', None):
                return source[p][1]
    return None


def switches(level):
    """{instance of the SwitchLevel archetype}"""
    return [p for p, cid in level.where.items() if level.comps[cid]['name'].replace('/', '\\').endswith('Script\\Mission\\SwitchLevel')]


def lift(level, node, target):
    """[one dict per panel] of a level-load lift."""
    logic = level.comps[level.entity(node)['func']]['ents'].values()
    top_first = says(level, node, 'Start_At_Top') == 'True'
    out = []
    for car in logic:
        kind = level.definition(car).split('\\')[-1] if car['variant'] == 'FUNCTION' else ''
        if kind not in ('Large_Lift', 'Internal_Lift'):
            continue
        top = 'top' in car['name'].lower()
        way = 'down' if top else 'up'
        panel = named(level, node + (car['id'],), PANEL)
        last = [e for e in logic if e['type'] == 'LogicDelay' and
                any(o == 'on_delay_finished' and level.entity(node + (t,))['name'] == ('started_descending' if top else 'started_ascending') for o, t, _ in e['links'])]
        assert len(last) == 1, (level.name(node), way, len(last))
        out.append({'node': named(level, panel, '0_1' if top else '3_1', 'CMD_PlayAnimation'), 'output': 'finished', 'first': top == top_first,
                    'steps': [(named(level, panel, 'PlayerTriggerBox_1'), 'disable', False), (panel, way, True), (panel, 'close_door_' + way, True)],
                    'holds': [(named(level, panel, 'TriggerBindCharacter_3' if top else 'TriggerBindCharacter_4'), 'bound_trigger'),
                              (named(level, target, 'TriggerBindCharacter_1'), 'bound_trigger')],
                    'sign': (node + (last[0]['id'],), 'on_delay_finished'), 'rest': ('on_delay_finished', True)})
    assert len(out) == 2 and sum(r['first'] for r in out) == 1, (level.name(node), out)
    return out


def train(level, node, target):
    leaving = named(level, node, 'LogicOnce_2_TransLeaving')
    return [{'node': named(level, node, 'UTB_Transition'), 'output': 'on_use', 'first': True,
             'steps': [(named(level, node, 'LogicGate_LevelSwapperGate_1'), 'trigger', False)],
             'holds': [(named(level, target, 'TriggerBindCharacter_1'), 'bound_trigger')],
             'sign': (leaving, 'on_success'), 'rest': ('trigger', False)}]


def shuttle(level, end):
    """The press of a mission's end that hangs on a shuttle; None when no shuttle leads to the MissionComplete instance `end`."""
    import beats
    wanted = level.pair(end)
    for node, cid in level.where.items():
        if not node or not level.definition(level.entity(node)).endswith(SHUTTLE):
            continue
        for output in ('Used', 'Finished'):
            reach = beats.walk(level, node, output, through_state=False)
            # the mission's script names its own pin `MissionComplete`; the instance that ends it hangs on that
            if any(m == 'MissionComplete' or level.pair(level.resolve(t)[0]) == wanted for t, m in reach.get('exit', ())):
                return {'node': node, 'output': output, 'first': True, 'steps': [(node, output, True)],
                        'holds': [(named(level, node, 'TriggerBindCharacter_2'), 'bound_trigger')]}
    return None


def find(level):
    """(presses, exits, trains that stay in the level) of a level. exits: [{'exit' the SwitchLevel archetype's instance, 'press' its first press or None, 'sign', 'rest'}]."""
    into = {}
    targets = set(switches(level))
    for path, cid in level.where.items():
        for e in level.comps[cid]['ents'].values():
            for o, t, m in e['links']:
                if m == 'SwitchLevel':
                    r, _ = level.resolve(path + (t,))
                    if r in targets:
                        into.setdefault(r, []).append((level.resolve(path + (e['id'],))[0], o))
    presses, out, inner = [], [], []
    for target in sorted(targets & into.keys()):
        holder = target[:-1]
        kind = level.definition(level.entity(holder)).split('\\')[-1] if holder else ''
        if kind in (SMALL, LARGE):
            rows = lift(level, holder, target) if says(level, holder, 'Use_level_load_logic', 'use_level_load') == 'True' else []
        elif kind == 'Suicide_Barriers':
            rows = train(level, holder, target) if says(level, holder, 'Use_level_switch') == 'True' else []
            inner += [] if rows else [holder]
        else:
            ends = [n for n, o in into[target] if o == 'finished' and level.definition(level.entity(n)).split('\\')[-1] == 'MissionComplete']
            if ends:
                assert len(ends) == 1, level.name(target)
                press = shuttle(level, ends[0])
                presses += [press] if press else []
                out.append({'exit': target, 'press': press, 'sign': (named(level, ends[0], 'SetFloat_1'), 'triggered'), 'rest': ('trigger', False)})
            continue
        for r in rows:
            r['exit'] = target
            if r['first']:
                out.append({'exit': target, 'press': r, 'sign': r['sign'], 'rest': r['rest']})
        presses += rows
    return presses, out, inner
