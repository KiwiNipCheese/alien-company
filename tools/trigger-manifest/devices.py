"""Every device a player can use must be shared: by a beat (beats.py), by a channel whose generated table holds that very
instance (src/game/levels/<LEVEL>.inc, lift_catalog.h), or be left out below with a reason. generate.py fails on anything else.

Three questions, for every session level:
  use points   each prompt, minigame, terminal page and button mash, at any depth: what carries it?
  outcomes     each output of a usable device that the script listens to and that a use can cause: does it reach both machines?
  parts        the same for a part INSIDE a device that the level listens to by alias or proxy, past the device's own outputs:
               the two levers of TECH_RND's conduit, APOLLO's memory units, the look at the ion torch's vent.
"""
import collections
import os
import re

import beats

USE = {'UI_Icon': ('start',), 'Minigames': ('on_success', 'on_failure'), 'TerminalContent': ('selected',),
       'ButtonMashPrompt': ('on_back_to_zero', 'on_degrade', 'on_mashed', 'on_reached_max_charge')}
STORY = beats.STORY | {'door', 'npc', 'exit'}
STILL = ('disable', 'suspend', 'reset', 'stop', 'hide', 'lock', 'purge', 'apply_stop', 'set_false', 'refresh')   # what makes nothing happen
# Which archetypes a channel's table entry speaks for: the entry and the use point meet in one of these. A station or a telescope
# that has a door somewhere inside is no door.
CHANNELS = {
    'Doors': r'(Door|Iris|Shutter|Airlock|vent_y075$|Large_Lift$|Internal_Lift$|Suicide_Barriers$)',      # lifts: lift_policy.h, or a level exit
    'Tools': r'(Door|Hacking)',
    'Traversals': r'(ladder_scalable$|Door_floor_vent_logic$)',
    'Pickups': r'pickup_common$',
    'Hiding': r'Hiding_',
}
# Use points nothing carries, on purpose. The key is an archetype anywhere around the use point.
LEFT_OUT = {
    'Container_SCRIPT': "loot: each player's own",
    'Save_Terminal': "the user's own save; it brings a downed partner back (spectate_station)",
    'Rewire': 'its toggles have their own channel (rewire_relay.cpp); the rest is the reader\'s map page',
    'Terminal_Interaction': "opens the reader's own screen; what it tells the level is a beat of its own",
    'TerminalContent': "a page on the reader's own screen; pages that tell the level something are beats",
    'Terminal_Random_Content': "a page on the reader's own screen",
    'ID_Tag': "each player's own collection", 'AudioLog_Recorder': "each player's own archive",
    'NostromoLog_Terminal': "each player's own archive",
    'Window_45_L_Toliet': 'a pane that turns opaque: looks only', 'Ent_Sys_Private_Room': 'a room\'s own screen: looks only',
    'Ent_Sys_Private_Room_Closed': 'a room\'s own screen: looks only',
    'storage_column_selector': 'a test selector', 'UI_Selector': 'a test selector',
    '_AmbulanceShuttle_Animated': 'a level exit its user rides; the level transition takes both along',
    'WeaponGiveToPlayerPickup_Boltgun': 'a weapon: access_wire.h Gear gives it to both',
    'CuttingTool_Tier1': 'a gating tool: access_wire.h Party gives it to both; taking it is M12_Pt01/Use_PickupCuttingTool_T1',
    'Sweeper': 'its highlight only; Terminal_Section_1/Use_1 works it',
    'TinyButton': "nothing in the level listens to it: its own lamp and click",
    'Microview': 'nothing in the level listens to it: the reader\'s map', 'Wall_Terminal': 'nothing in the level listens to it: the reader\'s map',
    'Investigation_System': 'nothing in the level listens to it',
    'Radiactive_Tunnel_Maintenance_Door': 'its icon only marks the map; the door opens by itself (Doors)',
    'GasMask': "a gating tool: access_wire.h Party gives it to both",
    'Radio_Scanner': 'both players are given their own by the level (LV-426); nobody picks it up',
}
LEFT_OUT_BY_RULE = (r'Blueprint_', "a blueprint: access_wire.h Party gives it to both")
STRUGGLE = "a grab's own struggle: only the grabbed player's body"
# Outcomes, by archetype.output or level:instance.output.
BODY = "it moves the user's own body (a mantle, a vault, a scene)"
OWN_WAY = "where the climber is: its own zones, map floor and sounds, as with a volume it walks through"
LEFT_OUT_OUTPUTS = {
    'Container_SCRIPT.emptied': 'the emptied container goes to sleep where it was emptied',
    'Rewire.on_closed': "the reader's map page", 'Rewire.on_started': "the reader's map page", 'Rewire.on_stopped': "the reader's map page",
    'flare.pickup_collected': "each player's own item; the line and the hint are for the one who takes it",
    '_AmbulanceShuttle_Animated.Finished': 'a level exit its user rides', '_AmbulanceShuttle_Animated.Launch': 'a level exit its user rides',
    '_AmbulanceShuttle_Animated.Used': 'a level exit its user rides',
    'ladder_scalable.exit_at_the_top': OWN_WAY, 'ladder_scalable.exit_at_the_bottom': OWN_WAY, 'ladder_scalable.StartAtTop': OWN_WAY,
    'ladder_scalable.StartAtBottom': OWN_WAY, 'ladder_scalable.Started_climbing': OWN_WAY,
    'TerminalContent.selected': "a page that is read aloud and kept in its reader's own archive",
    'SCI_HOSPITALLOWER:M10_E3/ButtonMashPrompt_1.on_mashed': STRUGGLE, 'SCI_HOSPITALLOWER:M10_E3/ButtonMashPrompt_4.on_mashed': STRUGGLE,
    'SCI_HOSPITALLOWER:M10_E3/ButtonMashPrompt_5.on_mashed': STRUGGLE,
    'ENG_TOWPLATFORM:DOCKING_ARM_STATIC/Use_2.used': BODY,
    'HAB_AIRPORT:M04_Pt01/Use_FAKE_main_brace.used': BODY,
    'TECH_HUB:Server_Hub_1/A1_T0001_TEX_3820.selected': 'a page that asks whether its reader has the keycard, and is read aloud',
    'HAB_AIRPORT:M04_Pt01/Use_2.used': "batteries taken from Axel: its user's own item",
    'HAB_CORPORATEPENT:ENVIRONMENT_CorporatePent_1/Use_1.used': BODY, 'SCI_ANDROIDLAB:ENVIRONMENT_AndroidLab_2/Use_4.used': BODY,
    'SCI_HOSPITALLOWER:M10_E3/[M10]Use_EscapeLadder.used': BODY, 'TECH_HUB:Server_Hub_1/Use_1.used': BODY,
    'TECH_HUB:Server_Hub_1/Use_3.used': BODY, 'TECH_HUB:Stairwell_Section_1/Use_2.used': BODY,
    # Parts of a device ('<archetype>/<part>.<output>').
    'Window_45_L_Toliet/ToiletButton.start': "it puts its user's own weapon away", 'Window_45_L_Toliet/ShutterButton.start': "it puts its user's own weapon away",
    'Dial_system/start.triggered': "the console's own look: it goes with its user's animation (device_stages.h kCueParts)",
    'Dial_system/is_ready.on_true': "the console's own look: it goes with its user's animation (device_stages.h kCueParts)",
    'ENG_TOWPLATFORM:Tunnels_Section_1/Fall_Ladder.Idle_Active': 'the ladder falls with its climber; each player has that fall itself',
}


def tables(path):
    """{channel: {instance path below the root}} of a level's generated .inc."""
    with open(path, encoding='utf-8') as f:
        text = f.read()
    pool = [int(x, 16) for x in re.findall(r'0x([0-9A-F]{8})u', re.search(r'Pool\[\]=\{(.*?)\};', text, re.S)[1])]
    out = {}
    for name in ('Doors', 'Pickups', 'Tools', 'Hiding', 'Traversals'):
        m = re.search(r' ' + name + r'\[\]=\{(.*?)\n\};', text, re.S)
        rows = (re.search(r'\{(\d+),(\d+)\}', line) for line in (m[1].splitlines() if m else ()))
        out[name] = {tuple('%08X' % x for x in pool[int(r[1]) + 1:int(r[1]) + int(r[2])]) for r in rows if r}
    return out


def fired(level, start, inside=None):
    """Every (node, output) that `start` [(node, output)] sets off, taken generously: any entity a signal reaches gives all its
    outputs, but a device's own use is never one. inside: stay below this node; its own output pins are included."""
    seen, order = set(start), list(start)
    arrived = set()

    def give(n, o):
        if (n, o) not in seen:
            seen.add((n, o))
            order.append((n, o))
    for n, o in order:
        for target, method in level.links(n, o):
            if method in beats.DATA_PINS or method == 'reference':
                continue
            t, e = level.resolve(target)
            if e is None or (t, method) in arrived:
                continue
            arrived.add((t, method))
            if e['variant'] == 'VARIABLE':
                if inside is None or t[:-1][:len(inside)] == inside:
                    give(t[:-1], e['name'])
                continue
            if inside is not None and t[:len(inside)] != inside:
                continue
            if e['func'] in level.comps:
                for x in level.comps[e['func']]['ents'].values():
                    if x['variant'] == 'VARIABLE' and x['name'] == method:
                        give(t + (x['id'],), method)
                continue
            if e['type'] in USE or method.startswith(STILL):
                continue
            for x in level.outputs(t):
                give(t, x)
    return seen

def audit(name, level, rows, table):
    """[(what, where, why it is a problem)] of one level; [] when every device is accounted for. rows: beats.build's."""
    comps = level.comps
    where = {}
    for path, cid in level.where.items():
        for e in comps[cid]['ents'].values():
            where[level.pair(path + (e['id'],))] = path + (e['id'],)
    relayed = [(where[r['leaf'], r['parent']], r['output']) for r in rows if r['cls'] != 'skip']
    beat_nodes = {n for n, _ in relayed}
    beat_above = {n[:k] for n in beat_nodes for k in range(1, len(n) + 1)}
    runs = fired(level, relayed + [s for r in rows if r['cls'] != 'skip' for s in step_starts(level, r['steps'])])
    above = {a: {p[:k] for p in s for k in range(1, len(p) + 1)} for a, s in table.items()}
    runs |= fired(level, [(n, m) for r in rows for n, m, fires in r.get('outs', ()) if fires])
    skipped = {(where[r['leaf'], r['parent']], r['output']): r['why'] for r in rows if r['cls'] == 'skip'}

    def arch(n):
        e = level.entity(n)
        return level.definition(e).split('\\')[-1] or e['type']

    def carrier(node):
        """What carries the use point, or the written reason why nothing does; None: neither."""
        chain = [node[:k] for k in range(1, len(node) + 1)]
        chain = [q for q in chain if not beats.is_script(level.definition(level.entity(q)))]
        kind = level.entity(node)['type']
        if any(q in beat_nodes or (arch(q) in beats.DEVICES and q in beat_above) for q in chain) or any((node, o) in runs for o in USE[kind]):
            return 'beat'
        for a, nodes in above.items():
            meet = next((q for q in reversed(chain) if q in nodes), None)
            if meet and re.match(CHANNELS[a], arch(meet)):
                return a
        for q in chain:
            if arch(q) in LEFT_OUT:
                return 'left out: ' + LEFT_OUT[arch(q)]
            if re.match(LEFT_OUT_BY_RULE[0], arch(q)):
                return 'left out: ' + LEFT_OUT_BY_RULE[1]
        if kind == 'ButtonMashPrompt' and any(f'{name}:{level.name(node)}.{o}' in LEFT_OUT_OUTPUTS for o in USE[kind]):
            return 'left out: ' + STRUGGLE
        device = chain[0]
        if not level.outputs(node) or (arch(device) == 'Use' and 'used' not in level.outputs(device)):
            return 'nothing in the level listens to it'
        if arch(device) == 'Use' and any((device, 'used') == k for k in skipped):
            return 'left out: ' + skipped[device, 'used']
        return None

    problems, points = [], {}
    for path, cid in level.where.items():
        for e in comps[cid]['ents'].values():
            if e['variant'] == 'FUNCTION' and e['type'] in USE:
                node = path + (e['id'],)
                points[node] = carrier(node)
                if points[node] is None:
                    problems.append(('use point', ' > '.join(arch(node[:k]) for k in range(1, len(node) + 1)), level.name(node)))
    inside = collections.defaultdict(list)
    for n in points:
        for k in range(1, len(n) + 1):
            inside[n[:k]].append(n)
    for path, cid in level.where.items():
        if not beats.is_script(beats.norm(comps[cid]['name'])):
            continue
        for e in comps[cid]['ents'].values():
            node = path + (e['id'],)
            if e['variant'] != 'FUNCTION' or not inside[node] or beats.is_script(level.definition(e)) or not level.outputs(node):
                continue
            if any(node in above[a] for a in above if a not in ('Pickups', 'Traversals')) and all(points[p] for p in inside[node]):
                continue                                               # the channel works the device itself on both machines
            if e['type'] in USE:
                caused = set(USE[e['type']])
            else:
                caused = {o for n, o in fired(level, [(p, o) for p in inside[node] for o in USE[level.entity(p)['type']]], node) if n == node}
            for o in level.outputs(node):
                if o not in caused or (node, o) in runs or f'{name}:{level.name(node)}.{o}' in LEFT_OUT_OUTPUTS:
                    continue
                reach = beats.walk(level, node, o, through_state=False)
                hit = sorted(set(reach) & STORY)
                if o == 'selected' and set(hit) - {'speech'}:
                    problems.append(('outcome', f'{arch(node)}.{o}', f'{level.name(node)} -> more than the page itself: {hit}'))
                elif hit and f'{arch(node)}.{o}' not in LEFT_OUT_OUTPUTS:
                    problems.append(('outcome', f'{arch(node)}.{o}', f'{level.name(node)} -> ' + ', '.join(level.name(t) + '.' + m for c in hit for t, m in reach[c][:2])
                                     + (f' [{skipped[node, o]}]' if (node, o) in skipped else '')))
    for node, reds in level.redirects.items():
        chain = [node[:k] for k in range(1, len(node))]
        device = next((q for q in chain if not beats.is_script(level.definition(level.entity(q)))), None)     # what stands in the level, the part inside it
        if device is None or not inside[device] or level.entity(node) is None:
            continue
        # The channel works the device itself on both machines (as above); a lift's ride and calls are the host's lift's (LFT1), its way out exits.py's.
        if any(device in above[a] for a in above if a not in ('Pickups', 'Traversals')) or arch(device).startswith('Lift_logic'):
            continue
        caused = None
        for o in sorted(beats.heard_outside(level, node, device)):
            reach = beats.walk(level, node, o, through_state=False)
            hit = sorted(set(reach) & (STORY | {'exit', 'movie'}))
            if not hit or (node, o) in runs or f'{name}:{level.name(node)}.{o}' in LEFT_OUT_OUTPUTS or f'{arch(device)}/{level.entity(node)["name"]}.{o}' in LEFT_OUT_OUTPUTS:
                continue
            if caused is None:
                caused = fired(level, [(p, x) for p in inside[device] for x in USE[level.entity(p)['type']] + (('highlight',) if level.entity(p)['type'] == 'UI_Icon' else ())], device)
            if (node, o) in caused:
                problems.append(('part', f'{arch(device)} > {level.name(node)}.{o}', 'the level listens to it from outside -> ' +
                                 ', '.join(level.name(t) + '.' + m for c in hit for t, m in reach[c][:2])))
    return problems, points


def step_starts(level, steps):
    """What a row's steps set off on the other machine: [(node, output)]."""
    out = []
    for t, m in steps:
        t, e = level.resolve(t)
        if e is None:
            continue
        if e['func'] in level.comps:
            out += [(t + (x['id'],), m) for x in level.comps[e['func']]['ents'].values() if x['variant'] == 'VARIABLE' and x['name'] == m]
        elif e['type'] not in USE and not m.startswith(STILL):
            out += [(t, x) for x in level.outputs(t)]
    return out


# Whose use the partner's prompt waits for (src/net/device_in_use.h): never things a player takes, hides in, climbs through or rides away in.
NO_HOLD_HOW = re.compile(r'Hiding|Pickups|Traversals|left out: (a blueprint|a gating tool|a weapon|a level exit|loot|each player)')
NO_HOLD_IN = re.compile(r'Container_SCRIPT|pickup_common|Hiding_|ladder_scalable|vent_y075|Door_floor_vent_logic|Door_Sml_Low_Vent|ID_Tag|AudioLog_Recorder|NostromoLog|'
                        r'Wall_Generator|Power_Generator_Control|Power_InteractionHousing')      # cranks: until inuse_crank has passed


def holds(level, node, how, limit=3000):
    """Does the prompt's press hold its user? 0: never, or it is left alone; 2: it starts an Interaction (the entity that takes the
    player's controls) of its own device, at most two composites up and two down; 1: not by the export, only by what the player then does."""
    chain = [level.definition(level.entity(node[:k])).split('\\')[-1] for k in range(1, len(node))]
    if NO_HOLD_HOW.match(how) or any(NO_HOLD_IN.match(c) for c in chain):
        return 0
    seen, order = {(node, 'start')}, [(node, 'start')]
    for n, o in order:
        if len(order) > limit:
            break
        for target, method in level.links(n, o):
            if method in beats.DATA_PINS or method == 'reference':
                continue
            t, e = level.resolve(target)
            if e is None:
                continue
            if e['type'] == 'Interaction' and method == 'start_interaction':
                common = 0
                while common < min(len(t), len(node)) - 1 and t[common] == node[common]:
                    common += 1
                if len(node) - 1 - common <= 2 and len(t) - 1 - common <= 2:
                    return 2
                continue
            if e['variant'] == 'VARIABLE':
                following = [(t[:-1], e['name'])]
            elif e['func'] in level.comps:
                following = [(t + (x['id'],), method) for x in level.comps[e['func']]['ents'].values() if x['variant'] == 'VARIABLE' and x['name'] == method]
            elif e['type'] in USE or method.startswith(STILL):
                continue
            else:
                following = [(t, x) for x in level.outputs(t)]
            for q in following:
                if q not in seen:
                    seen.add(q)
                    order.append(q)
    return 1


def check(name, level, rows, inc):
    """[(leaf, parent, how, name, hold)] of the level's prompts; ends the generation when a device is not accounted for."""
    problems, points = audit(name, level, rows, tables(inc))
    if problems:
        raise SystemExit('\n'.join([f'{name}: {len(problems)} device(s) neither shared nor left out with a reason (devices.py, beats.py DEVICES):'] +
                                   [f'  {kind}: {what}: {where}' for kind, what, where in problems]))
    # The panels that take a level's exit (class Exit: lifts and trains, in the instance of their prompt) have their own rule for two hands (beat_policy.h).
    exits = {r['parent'] for r in rows if r['cls'] == 'Exit'}
    out = [(*level.pair(n), how, level.name(n[:-1] if len(n) > 2 else n), 0 if level.pair(n)[1] in exits else holds(level, n, how))
           for n, how in points.items() if level.entity(n)['type'] == 'UI_Icon']
    return sorted(out)


def emit(levels, sources):
    """src/game/device_catalog.h."""
    hows = sorted({p[2] for lv in levels for p in lv['devices']}, key=lambda h: (h.startswith('left out'), h.startswith('nothing'), h))
    shared = sum(not h.startswith(('left out', 'nothing')) for h in hows)
    out = ['#pragma once', '#include <cstdint>', "// Generated by tools/trigger-manifest/generate.py (devices.py) from each session level's CATHODE export:"] + sources(levels) + [
        '// Do not edit. Every prompt (UI_Icon) a player can use, by its script pair, and what carries its use to the other machine:',
        '// a beat (beat_catalog.h), a channel with a table of its own, or nothing, for the reason given. The log says when a player uses',
        '// something nothing carries (src/game/beat_relay.cpp DeviceLog). Rows sorted by (leaf, parent).',
        'namespace aimp::device_catalog {', 'struct Point { uint32_t leaf, parent; uint16_t how; uint8_t hold; };   // hold: devices.py holds()', 'inline constexpr const char* Hows[] = {'] + \
        [f'    "{beats_text(h)}",' for h in hows] + ['};', f'inline constexpr unsigned HowCount = {len(hows)}, SharedHows = {shared};   // the first SharedHows are carried']
    index = {h: i for i, h in enumerate(hows)}
    for lv in levels:
        out.append(f'inline constexpr Point {lv["level"]}[] = {{')
        rows = [f'{{0x{a:08X}u,0x{b:08X}u,{index[h]},{hold}}},' for a, b, h, _, hold in lv['devices']]
        out += ['    ' + ''.join(rows[i:i + 5]) for i in range(0, len(rows), 5)] + ['};']
    out += ['struct Table { const char* level; const Point* points; unsigned count; };', 'inline constexpr Table Tables[] = {']
    out += [f'    {{"{lv["level"]}",{lv["level"]},{len(lv["devices"])}}},' for lv in levels] + ['};', '}  // namespace aimp::device_catalog', '']
    return '\n'.join(out)


def beats_text(how):
    return how.replace('\\', '/').replace('"', "'")
