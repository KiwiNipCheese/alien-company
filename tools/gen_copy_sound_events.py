"""Generate src/game/full_player_audio_events.h: the Wwise events the other player's copy may post.

    .tools\\re-venv\\Scripts\\python.exe tools\\gen_copy_sound_events.py [--sound DIR] [--check]
    ... --explain FOOTSTEPS Play_Pistol_Fire 0x6E7DB0F2     # one verdict per table

Reads every DATA/SOUND bank (*.BNK, language folders included) read-only and never starts the
game. Event ids are AK GetIDFromString (82C320): FNV-1 32 of the lowercased name. Two tables:

  Allowed: posts on the copy's own sound objects (component body+11A0, HEAD +180, BODY +184),
  which carry Character_Type PLAYER2 once full_player_audio.cpp has applied the engine's own
  value for a player it does not own (391030). Listed only if
    * every Play target, resolved with Character_Type = PLAYER2 (that switch package or the
      container's default; every package of any other switch), reaches only sounds positioned
      3D by the game object (not 2D, not a 3D user path, not music); a node that is not in
      any bank cannot play and is ignored;
    * a dynamic dialogue event (FOOTSTEPS, impacts) resolves, over the argument paths whose
      Character_Type is PLAYER2 or the wildcard, to NPC content: some 3D sounds and at most
      10% 2D (the NPC footstep tree plays 2D on one surface when running; NPCs do the same);
      no matching path resolves to nothing;
    * every other action is scoped to the posting object (SetSwitch, *_O actions), or is an
      element stop/pause/resume/break/seek of something with 3D sounds the copy can start.
      SetState, global RTPC, mute/volume/LPF/pitch, triggers, Stop_ALL and global stops of
      player-only (2D) content change the listener's whole mix and are not listed.

  EquipmentAllowed: posts by the Sound entities of the copy's private weapon graphs, on their
  own object, which Pistol_SharedScript-style scripts switch to Security_Guard (the copy fails
  FilterIsLocalPlayer). Same rules with Security_Guard, except that content mixing 3D with 2D
  layers passes, as an armed NPC plays it (Play_Pistol_Fire: 25 positioned, 11 2D layers);
  2D-only player foley (reload, shell drop) and mix setters (Weapon_Type) do not.

Unknown events are not listed, so the runtime drops them (fail closed: a silent partner is
better than one in your head). --check exits 1 when the checked-in header differs.
"""
from __future__ import annotations

import argparse
import glob
import hashlib
import os
import struct
import sys
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_SOUND = Path('C:/Program Files (x86)/Steam/steamapps/common/Alien Isolation/DATA/SOUND')
OUTPUT = ROOT / 'src' / 'game' / 'full_player_audio_events.h'
DIALOGUE_2D_SHARE = 0.10


def wwise_id(text: str) -> int:
    """AK::SoundEngine::GetIDFromString (retail 82C320): FNV-1 32 over the lowercased name."""
    h = 0x811C9DC5
    for c in text.lower().encode():
        h = (h * 0x01000193) & 0xFFFFFFFF
        h ^= c
    return h


CHARACTER_TYPE, PLAYER1, PLAYER2 = wwise_id('Character_Type'), wwise_id('PLAYER1'), wwise_id('PLAYER2')


class Reader:
    def __init__(self, data: bytes, at: int = 0):
        self.b, self.o = data, at

    def u8(self):
        v = self.b[self.o]; self.o += 1; return v

    def u16(self):
        v = struct.unpack_from('<H', self.b, self.o)[0]; self.o += 2; return v

    def u32(self):
        v = struct.unpack_from('<I', self.b, self.o)[0]; self.o += 4; return v

    def skip(self, n):
        self.o += n


def load_banks(sound: Path):
    paths = sorted(glob.glob(str(sound / '*.BNK')) + glob.glob(str(sound / '*' / '*.BNK')))
    if not paths:
        raise SystemExit(f'no banks under {sound}')
    objects, digest = {}, hashlib.sha256()
    for path in paths:
        data = Path(path).read_bytes()
        digest.update(os.path.relpath(path, sound).upper().encode() + struct.pack('<Q', len(data)))
        digest.update(hashlib.sha256(data).digest())
        at = 0
        while at + 8 <= len(data):
            tag, size = data[at:at + 4], struct.unpack_from('<I', data, at + 4)[0]
            if tag == b'HIRC':
                body = data[at + 8:at + 8 + size]
                count, o = struct.unpack_from('<I', body, 0)[0], 4
                for _ in range(count):
                    kind, length = body[o], struct.unpack_from('<I', body, o + 1)[0]
                    payload = body[o + 5:o + 5 + length]
                    oid = struct.unpack_from('<I', payload, 0)[0]
                    objects.setdefault(oid, (kind, payload))   # language duplicates share ids
                    o += 5 + length
            at += 8 + size
    return objects, len(paths), digest.hexdigest()


def node_base(r: Reader):
    """v88 NodeBaseParams up to the positioning block (same layout as the audit parser)."""
    out = {}
    r.u8()                                  # override parent FX
    effects = r.u8()
    if effects:
        r.u8()
        for _ in range(effects):
            r.u8(); r.u32(); r.u8(); r.u8()
    r.u32()                                 # output bus
    out['parent'] = r.u32()
    r.u8(); r.u8()                          # priority override / distance factor
    n = r.u8(); r.skip(n + 4 * n)           # props
    n = r.u8(); r.skip(n + 8 * n)           # ranged props
    out['override'] = r.u8()
    if out['override']:
        has2d, has3d = r.u8(), r.u8()
        out['2d'], out['3d'] = has2d, has3d
        if has2d:
            r.u8()
        if has3d:
            out['type3d'] = r.u32()
    out['end'] = r.o
    return out


def parse_nodes(objects):
    nodes, children = {}, defaultdict(list)
    for oid, (kind, payload) in objects.items():
        if kind not in (2, 5, 6, 7, 9):
            continue
        r = Reader(payload, 4)
        try:
            if kind == 2:                   # AkBankSourceData
                plugin = r.u32(); stream = r.u32(); r.u32(); r.u32()
                if stream != 1:
                    r.u32(); r.u32()
                r.u8()
                if (plugin & 0xF) == 2:
                    r.skip(r.u32())
            info = node_base(r)
        except (struct.error, IndexError):
            info = {'error': True}
        info['kind'] = kind
        nodes[oid] = info
        if not info.get('error') and info.get('parent'):
            children[info['parent']].append(oid)
    return nodes, children


def switch_packages(objects, nodes, children, oid):
    """(group, default, [(state, items)]) of a switch container, located by its child list."""
    payload, info = objects[oid][1], nodes[oid]
    kids = set(children.get(oid, []))
    for at in range(info['end'], len(payload) - 13):
        group, default = struct.unpack_from('<II', payload, at)
        count = struct.unpack_from('<I', payload, at + 9)[0]
        if not 0 < count <= 400 or at + 13 + 4 * count > len(payload):
            continue
        if set(struct.unpack_from(f'<{count}I', payload, at + 13)) != kids:
            continue
        q = at + 13 + 4 * count
        groups = struct.unpack_from('<I', payload, q)[0]; q += 4
        if groups >= 200:
            continue
        packages, ok = [], True
        for _ in range(groups):
            state, items = struct.unpack_from('<II', payload, q); q += 8
            if items > 400:
                ok = False; break
            packages.append((state, list(struct.unpack_from(f'<{items}I', payload, q)))); q += 4 * items
        if ok:
            return group, default, packages
    return None


class Census:
    def __init__(self, objects, character_type=PLAYER2):
        self.objects = objects
        self.character_type = character_type
        self.nodes, self.children = parse_nodes(objects)
        self.switches = {}
        self.positions = {}

    def switch(self, oid):
        if oid not in self.switches:
            self.switches[oid] = switch_packages(self.objects, self.nodes, self.children, oid)
        return self.switches[oid]

    def position(self, oid):
        """Effective positioning: the nearest ancestor (or self) that overrides it."""
        if oid in self.positions:
            return self.positions[oid]
        at, depth, result = oid, 0, 'root'
        while at in self.nodes and depth < 64:
            n = self.nodes[at]
            if n.get('error'):
                result = 'error'; break
            if n.get('override'):
                result = '2d' if n.get('2d') else ('3d' if n.get('type3d') == 1 else '3d-path')
                break
            if not n.get('parent') or n['parent'] not in self.nodes:
                result = 'root'; break
            at, depth = n['parent'], depth + 1
        self.positions[oid] = result
        return result

    def reach(self, root):
        """Positioning census of the sounds a Play of `root` can start on an object whose
        Character_Type switch is self.character_type (PLAYER2 for the copy's own objects)."""
        found, stack, seen = Counter(), [root], set()
        while stack:
            oid = stack.pop()
            if oid in seen:
                continue
            seen.add(oid)
            if oid in self.objects and self.objects[oid][0] in (10, 11, 12, 13):
                found['music'] += 1; continue
            n = self.nodes.get(oid)
            if n is None:
                found['absent'] += 1; continue
            if n['kind'] == 2:
                found[self.position(oid)] += 1; continue
            if n['kind'] == 6 and (info := self.switch(oid)):
                group, default, packages = info
                states = dict(packages)
                if group == CHARACTER_TYPE:
                    ct = self.character_type
                    stack.extend(states[ct] if ct in states else states.get(default, []))
                else:
                    for _, items in packages:
                        stack.extend(items)
                continue
            stack.extend(self.children.get(oid, []))
        return found


def dialogue_tree(payload):
    r = Reader(payload, 4)
    r.u8()
    depth = r.u32()
    groups = [r.u32() for _ in range(depth)]
    r.skip(depth)
    size = r.u32()
    r.u8()
    tree = payload[r.o:r.o + size]
    rows = [struct.unpack_from('<IHHHH', tree, i) for i in range(0, size - size % 12, 12)]
    leaves = []

    def walk(index, level, path):
        key, first, count, _, _ = rows[index]
        if level == depth:
            leaves.append((path, first | (count << 16)))
            return
        for child in range(first, first + count):
            if child < len(rows):
                walk(child, level + 1, path + [rows[child][0]])
    if rows:
        walk(0, 0, [])
    return groups, leaves


GLOBAL_STOPPERS = {0x01, 0x02, 0x03, 0x1C, 0x1E}     # stop, pause, resume, break, seek


def classify(census: Census, oid, mixed_ok=False):
    """(safe, reason) for one event (HIRC 4) or dynamic dialogue event (HIRC 15).

    mixed_ok: content an NPC of that Character_Type plays itself (a Security_Guard pistol
    shot carries 11 2D layers next to 25 positioned sounds) passes if anything in it is 3D."""
    kind, payload = census.objects[oid]
    if kind == 15:
        try:
            groups, leaves = dialogue_tree(payload)
        except (struct.error, IndexError, RecursionError):
            return False, 'dialogue_unparsed'
        # The copy's Character_Type argument is PLAYER2 (sound component +108/+10C): only its
        # own branch or the wildcard (0) can match; no match resolves to nothing.
        ct = groups.index(CHARACTER_TYPE) if CHARACTER_TYPE in groups else None
        total = Counter()
        for path, audio in leaves:
            if ct is not None and path[ct] not in (0, census.character_type):
                continue
            if audio:
                total.update(census.reach(audio))
        three, two = total['3d'], sum(total[k] for k in ('2d', '3d-path', 'root', 'error', 'music'))
        if not three and not two:
            return True, 'dialogue_resolves_to_nothing'
        if not three:
            return False, 'dialogue_2d'
        return (mixed_ok or two <= DIALOGUE_2D_SHARE * (two + three)), 'dialogue'
    r = Reader(payload, 4)
    actions = [r.u32() for _ in range(r.u32())]
    reason, plays = 'empty', Counter()
    for action in actions:
        if action not in census.objects or census.objects[action][0] != 3:
            continue                                   # not loaded: never executes
        a = Reader(census.objects[action][1], 4)
        atype, target = a.u16(), a.u32()
        category, scope = atype >> 8, atype & 0xFF
        if category in (0x04, 0x05):                   # Play, PlayAndContinue
            plays.update(census.reach(target))
        elif scope & 1:                                # SetSwitch and every *_O action
            continue
        elif category in GLOBAL_STOPPERS and scope == 0x02:
            if not census.reach(target)['3d']:
                return False, 'global_stop_of_player_content'
        else:
            return False, f'global_action_{atype:04X}'
    unpositioned = sum(plays[k] for k in ('2d', '3d-path', 'root', 'error', 'music'))
    if unpositioned and not (mixed_ok and plays['3d']):
        return False, 'plays_2d_or_unpositioned'
    if plays['3d']:
        reason = 'plays_3d_with_npc_2d_layers' if unpositioned else 'plays_3d'
    return True, reason


SECURITY_GUARD = wwise_id('SECURITY_GUARD')
# Allowed: the copy's own sound objects (Character_Type PLAYER2 once applied).
# EquipmentAllowed: sound objects of the copy's private weapon/tool graphs. Their
# Pistol_SharedScript-style SoundSetSwitch picks Security_Guard for an owner that
# FilterIsLocalPlayer rejects (it compares with the manager's local player, +58).
TABLES = (('Allowed', PLAYER2, False,
           "the copy's own objects, Character_Type PLAYER2: positioned content only"),
          ('EquipmentAllowed', SECURITY_GUARD, True,
           "the copy's private weapon graphs, Character_Type Security_Guard: what an armed NPC plays"))


def generate(sound: Path):
    objects, banks, digest = load_banks(sound)
    events = sorted(oid for oid, (kind, _) in objects.items() if kind in (4, 15))
    tables = {}
    for label, character_type, mixed_ok, _ in TABLES:
        census = Census(objects, character_type)
        safe, reasons, verdicts = [], Counter(), {}
        for oid in events:
            ok, why = classify(census, oid, mixed_ok)
            verdicts[oid] = (ok, why)
            reasons[('allowed ' if ok else 'blocked ') + why] += 1
            if ok:
                safe.append(oid)
        tables[label] = (safe, reasons, verdicts)
    return tables, events, banks, digest


def render(tables, events, banks, digest):
    lines = [
        '#pragma once',
        '// GENERATED by tools/gen_copy_sound_events.py from the retail DATA/SOUND banks. Do not edit.',
        f'// {banks} banks, bank-set sha256 {digest}.',
        f'// {len(events)} events/dialogue events.',
        '#include <cstdint>',
        'namespace aimp::full_player_audio_events {',
        f'inline constexpr uint32_t EventCount = {len(events)}u;',
        f'inline constexpr char BankSetSha256[] = "{digest}";',
    ]
    for label, _, _, meaning in TABLES:
        safe, reasons, _ = tables[label]
        lines.append(f'// {label}: {meaning}. {len(safe)} events; sorted ascending (std::binary_search).')
        for key, count in sorted(reasons.items()):
            lines.append(f'//   {key}: {count}')
        lines.append(f'inline constexpr uint32_t {label}[] = {{')
        for i in range(0, len(safe), 8):
            lines.append('    ' + ','.join(f'0x{v:08X}u' for v in safe[i:i + 8]) + ',')
        lines.append('};')
    lines += ['}', '']
    return '\n'.join(lines)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--sound', type=Path, default=DEFAULT_SOUND)
    parser.add_argument('--output', type=Path, default=OUTPUT)
    parser.add_argument('--check', action='store_true', help='compare with the checked-in header only')
    parser.add_argument('--explain', nargs='*', default=[], help='event names to classify and print')
    args = parser.parse_args(argv)
    tables, events, banks, digest = generate(args.sound)
    text = render(tables, events, banks, digest)
    if args.explain:
        for name in args.explain:
            eid = int(name, 16) if name.startswith('0x') else wwise_id(name)
            row = []
            for label, _, _, _ in TABLES:
                ok, why = tables[label][2].get(eid, (False, 'not_in_any_bank'))
                row.append(f'{label}: {"allowed" if ok else "blocked"} ({why})')
            print(f'{name} {eid:08X}: ' + '; '.join(row))
        return 0
    if args.check:
        current = args.output.read_text() if args.output.exists() else ''
        if current != text:
            print(f'{args.output} is stale; rerun without --check')
            return 1
        print(f'{args.output} matches {banks} banks')
        return 0
    args.output.write_text(text, newline='\n')
    print(f'wrote {args.output} from {banks} banks, {len(events)} events')
    for label, _, _, _ in TABLES:
        safe, reasons, _ = tables[label]
        print(f'  {label}: {len(safe)} allowed')
        for key, count in sorted(reasons.items()):
            print(f'    {key}: {count}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
