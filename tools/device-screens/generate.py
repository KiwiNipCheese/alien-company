"""The elements of the game's device screens the partner's machine follows (src/net/device_screen_catalog.h).

Reads the display tree out of the installed game's own movies (DATA/UI.PAK, GFX files) and writes the NAMES of the clips and text fields
whose state makes the picture: nothing of the movies themselves. Run with --check to compare with the file in the tree.
"""
import struct, sys
from pathlib import Path

GAME = Path(r'C:\Program Files (x86)\Steam\steamapps\common\Alien Isolation')
OUT = Path(__file__).resolve().parents[2] / 'src' / 'net' / 'device_screen_catalog.h'
FRAME, TEXT, HTML, ROTATION, VISIBLE, Y, WIDTH = 1, 2, 4, 8, 16, 32, 64
# name in the UI registry, file, `use` ([12F0DE8]+27084 while its player is at it), first root frame that is not followed (0: none), root frames that call out, load it for the mirror?
# ONCE: a movie that is good for one use a load; what it calls the game for is cut off as long as it is there only for the mirror.
# LOOPS: root frames a movie runs through over and over while nothing happens: told and shown as the first of them.
LOOPS = {'hacking_game': (41, 44), 'hacking_point_screen': (1, 180)}
MOVIES = [
    ('hacking_game', 'HACKINGV4.GFX', 1, 0, (), True),
    ('hacking_point_screen', 'SCREENHACKINGTERMINAL.GFX', 1, 0, (), False),
    ('reaction_game', 'REACTION_GAME.GFX', 2, 0, (), True),
    ('keypad_display', 'KEYPAD_DISPLAY.GFX', 5, 0, (76, 77), True),        # "incorrectCodeCallback", "correctCodeCallback". Loaded by the script near a keypad; the mirror asks only if it is not there
    ('keypad_control', 'KEYPAD_CONTROL.GFX', 5, 0, (), True),
    ('terminal_interaction', 'TERMINALINTERACTION.GFX', 6, 91, (95,), True),        # trans-out ends in "Close"
    ('rewire', 'REWIREV2.GFX', 3, 0, (132, 150), True),        # its cursor and its sounds begin; "Rewire_Close"
]
ONCE = {'rewire'}
# Clips that go round by themselves (frames from-to, up to twice): told as the first of them, played there and not stopped. Clips with frames that call out.
ROUND = {'rewire': {'system_%d_mc': ('text_mc', (2, 5, 8, 11)), 'location_%d_mc': ('text_mc', (2, 5))}}
CALLS = {'rewire/map_component_mc': (9, 46)}        # its way in and its way out are over: the game shuts the box in the level
# Set by the movies' scripts and by no frame.
SHOWN = {'tuning_indicator_mc', 'playlog_mc', 'select_log_mc', 'description_box_mc', 'description_txt', 'nostromo_mc', 'LM_link_mc', 'Sevastolink_mc', 'SevastoTwinkle_mc',
         'folder_entry_mc_0', 'folder_entry_mc_1', 'folder_entry_mc_2', 'folder_entry_mc_3'}
EXTRA = {'tuning_indicator_mc': ROTATION, 'txt_description_text': Y, 'scalingbar_mc': WIDTH}
MARKED = {'txt_description_text', 'txt_content_text'}
# Decoration that runs by itself, and fixed words: they stay in this player's own language.
SKIP = {'revealer_mc', 'reveal1_mc', 'reveal2_mc', 'reveal3_mc', 'reveal4_mc', 'reveal5_mc', 'reveal6_mc', 'txt_playlog', 'folder_title_mc', 'keypad_display/txt_text',
        'rewire/rewire_state_mc', 'rewire/instructions_txt', 'rewire/power_available_label_txt', 'rewire/network_capacity_label_txt', 'rewire/sys_info_mc',        # never shown; and outside the picture:
        'rewire/txt_currentLocation', 'rewire/current_name_txt', 'rewire/current_description_txt', 'rewire/current_locked_txt', 'rewire/system_count_txt'}
STILL = {'Sevastolink_mc', 'SevastoTwinkle_mc'}        # they play for themselves


def pak():
    data = (GAME / 'DATA' / 'UI.PAK').read_bytes()
    _, off, count, _ = struct.unpack_from('<4sIII', data, 0)
    names, p = [], 16
    for _ in range(count):
        e = data.index(b'\0', p)
        names.append(data[p:e].decode('latin1'))
        p = e + 1
    ends = struct.unpack_from('<%dI' % count, data, off + 16)
    out, start = {}, off + 16 + 4 * count
    for name, end in zip(names, ends):
        out[name.split('/')[-1]] = data[(start + 3) & ~3:end]
        start = end
    return out


def tags(b, p=0):
    while p < len(b):
        h, = struct.unpack_from('<H', b, p)
        p += 2
        size, kind = h & 63, h >> 6
        if size == 63:
            size, = struct.unpack_from('<I', b, p)
            p += 4
        yield kind, b[p:p + size]
        p += size
        if not kind:
            break


class Bits:
    def __init__(self, b, p):
        self.b, self.p = b, p * 8

    def take(self, n):
        v = 0
        for _ in range(n):
            v = v << 1 | (self.b[self.p >> 3] >> (7 - (self.p & 7))) & 1
            self.p += 1
        return v

    def end(self):
        return (self.p + 7) // 8


def placed(items):
    """(frames, [(character, name)]) of a timeline, first appearance first."""
    frames, out = 0, []
    for kind, x in items:
        if kind == 1:
            frames += 1
        if kind not in (26, 70):
            continue
        flags, more, p = x[0], x[1] if kind == 70 else 0, 2 if kind == 70 else 1
        p += 2
        if more & 8:
            p = x.index(b'\0', p) + 1
        char = None
        if flags & 2:
            char, = struct.unpack_from('<H', x, p)
            p += 2
        if flags & 4:
            r = Bits(x, p)
            for _ in range(2):
                if r.take(1):
                    r.take(2 * r.take(5))
            r.take(2 * r.take(5))
            p = r.end()
        if flags & 8:
            r = Bits(x, p)
            add, mul, n = r.take(1), r.take(1), r.take(4)
            r.take(4 * n * (add + mul))
            p = r.end()
        if flags & 16:
            p += 2
        if flags & 32 and char is not None:
            out.append((char, x[p:x.index(b'\0', p)].decode()))
    return frames, out


def elements(b, movie):
    rect = b[8] >> 3
    top = list(tags(b, 8 + (5 + 4 * rect + 7) // 8 + 4))
    clips = {struct.unpack_from('<H', x)[0]: placed(tags(x[4:])) for kind, x in top if kind == 39}
    texts = {struct.unpack_from('<H', x)[0] for kind, x in top if kind == 37}
    rows, index = [('', 0, FRAME)], {}

    def walk(at, children):
        for char, name in children:
            if name in SKIP or f'{movie}/{name}' in SKIP or char not in clips and char not in texts:
                continue
            props = (HTML if name in MARKED else TEXT) if char in texts else FRAME if clips[char][0] > 1 and name not in STILL else 0
            props |= EXTRA.get(name, 0) | (VISIBLE if name in SHOWN else 0)
            key = (at, name)
            if key not in index:
                index[key] = len(rows)
                rows.append((name, at, props))
            else:
                n, a, before = rows[index[key]]
                rows[index[key]] = (n, a, before | props)
            if char in clips:
                walk(index[key], clips[char][1])
    walk(0, placed(top)[1])
    # Only what leads to something that is followed.
    keep = set()
    for i in range(len(rows) - 1, -1, -1):
        if rows[i][2] or i in keep:
            keep.add(i)
            keep.add(rows[i][1])
    order = sorted(keep)
    goes = {(name % n, clip): frames for name, (clip, frames) in ROUND.get(movie, {}).items() for n in range(8)}
    return [(rows[i][0], order.index(rows[i][1]), rows[i][2], goes.get((rows[rows[i][1]][0], rows[i][0]), ()), CALLS.get(f'{movie}/{rows[i][0]}', ())) for i in order]


def text():
    files = pak()
    out = ['#pragma once', '#include <cstdint>', '// Generated by tools/device-screens/generate.py from the movies of the installed game: names of clips and text fields only.', '',
           'namespace aimp::device_screens {',
           'enum Prop : uint8_t { Frame = 1, Text = 2, Html = 4, Rotation = 8, Visible = 16, Y = 32, Width = 64 };',
           '// node 0: the movie itself; a parent comes before its children. round: frames a clip goes round in by itself (from, to; twice), one for all. out: its frames that call into the game.',
           'struct Node { const char* name; uint8_t parent, props, round[4], out[2]; };',
           '// use: what the game calls the device its player is at. last: the first frame of the movie that is not followed (0: all are). calls: frames that call into the game. load: the movie',
           '// is there only while somebody uses it. loop: root frames that go round and round, one for all. once: good for one use a load.',
           'struct Movie { const char* name; const Node* nodes; uint8_t count, use; uint16_t last, calls[2], loop[2]; bool load, once; };']
    table = []
    for name, file, use, last, calls, load in MOVIES:
        rows = elements(files[file], name)
        assert len(rows) < 128, (name, len(rows))
        out.append(f'inline constexpr Node k_{name}[] = {{')
        braces = lambda v: ', {' + ', '.join(map(str, v)) + '}'
        out += [f'    {{"{n}", {p}, {q}{braces(r) if r or c else ""}{braces(c) if c else ""}}},' for n, p, q, r, c in rows]
        out.append('};')
        calls = tuple(calls) + (0,) * (2 - len(calls))
        loop = LOOPS.get(name, (0, 0))
        table.append(f'    {{"{name}", k_{name}, {len(rows)}, {use}, {last}, {{{calls[0]}, {calls[1]}}}, {{{loop[0]}, {loop[1]}}}, {str(load).lower()}, {str(name in ONCE).lower()}}},')
    out += ['inline constexpr Movie kMovies[] = {', *table, '};', f'constexpr unsigned kMovieCount = {len(MOVIES)}, kNodesMost = 128;', '}  // namespace aimp::device_screens', '']
    return '\n'.join(out)


if __name__ == '__main__':
    new = text()
    if '--check' in sys.argv:
        same = OUT.exists() and OUT.read_text(encoding='utf-8') == new
        print('device screens: the catalog is', 'up to date' if same else 'OLD')
        sys.exit(0 if same else 1)
    OUT.write_text(new, encoding='utf-8', newline='\n')
    print(OUT, len(new))
