"""The ceiling vents the Alien waits above, for net/ambush_wire.h kVariants: every composite of every level with a PathfindingAlienBackstageNode, its two
kill animations and the Interaction its killtrap_anim_started begins. Compares the table in the source with the levels' exports.

    python tools/trigger-manifest/vents.py [<folder with LEVEL.jsonl>]        exit 1: a level has a vent the table does not know, or another id
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ROW = re.compile(r'\{"(\w+)", 0x([0-9A-F]{8})u, 0x([0-9A-F]{8})u, 0x([0-9A-F]{8})u, (?:0x([0-9A-F]{8})u|0)\}')


def vents(path):
    found, node_of = {}, {}
    with open(path, encoding='utf-8') as f:
        for line in f:
            if 'PathfindingAlienBackstageNode' not in line:
                continue
            r = json.loads(line)
            e = r.get('entity') or {}
            if e.get('type') != 'PathfindingAlienBackstageNode':
                continue
            links = {}
            for l in e.get('links') or []:
                links.setdefault(l['sourceParameter']['label'], []).append((l['targetEntity']['hex'], l['targetParameter']['label']))
            started = [t for t, pin in links.get('killtrap_anim_started', []) if pin == 'start_interaction']
            found[e['id']['hex']] = (r['composite']['name'].split('\\')[-1], links['Killtrap_alien'][0][0], links['Killtrap_victim'][0][0], started[0] if started else None)
    return found


def main():
    folder = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'tools' / 'level-manifest' / 'build' / 'entities'
    table = {m[2]: (m[1], m[3], m[4], m[5]) for m in ROW.finditer((ROOT / 'src' / 'net' / 'ambush_wire.h').read_text())}
    wrong, seen, files = [], set(), sorted(folder.glob('*.jsonl'))
    for path in files:
        for node, row in vents(path).items():
            seen.add(node)
            if table.get(node) != row:
                wrong.append(f'{path.stem}: {node} {row}, the table says {table.get(node)}')
    if not files:
        wrong.append(f'no level exports in {folder}')
    print('\n'.join(wrong) or f'{len(table)} kinds of vent, {len(seen)} of them in {len(files)} levels: the table is right')
    return 1 if wrong else 0


if __name__ == '__main__':
    sys.exit(main())
