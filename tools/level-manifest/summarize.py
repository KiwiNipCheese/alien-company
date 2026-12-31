"""Summarize generated level manifests into one table (markdown) and a compact JSON index."""
import collections
import json
import sys
from pathlib import Path

out = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).with_name('build') / 'json')
rows = []
HUMAN = {'HUMAN', 'CIVILIAN', 'SECURITY', 'INNOCENT', 'MELEE_HUMAN'}
FULLBODY = ['TAYLOR', 'RICARDO', 'SAMUELS', 'E_RIPLEY', 'VERLAINE', 'WAITS', 'HUGHES', 'AXEL', 'MORRIS', 'KUHLMAN', 'MARLOW']
for f in sorted(out.glob('*.json')):
    if f.name.startswith('_'):
        continue
    m = json.loads(f.read_text(encoding='utf-8'))
    s = m['summary']
    sp = collections.Counter(c['species'] for c in m['characters'])
    cps = [c for c in m['checkpoints'] if 'Debug_save_point' not in c['labels']]
    mission_cps = [c for c in cps if c['parameters'].get('mission_number') is not None]
    saves = [c for c in cps if c['parameters'].get('section') == 'Save_station']
    targets = sorted({(x['level'] or '?').replace('/', '\\').split('\\')[-1].upper() for x in m['switches']})
    arrivals = [c['labels'].split(' / ')[-2] for c in m['characters'] if c['species'] == 'PLAYER_SPAWN']
    aliens = [c for c in m['characters'] if c['species'] == 'ALIEN']
    rows.append({
        'level': m['level'], 'sha16': m['sha256'][:16], 'doors': s['doors'], 'pickups': s['pickups'],
        'spawners': s['pickupSpawners'], 'hack': s['hackStations'], 'mech': s['otherMechanisms'],
        'hiding': s['hidingPaths'], 'android': sp['ANDROID'], 'heavy': sp['ANDROID_HEAVY'],
        'alien': len(aliens), 'alienBackstage': sum(1 for a in aliens if 'Backstage' in a['labels']),
        'facehugger': sp['FACEHUGGER'], 'human': sum(sp[k] for k in HUMAN), 'actor': sp['ACTOR'],
        'arrivals': arrivals, 'switchTargets': targets, 'switches': s['switches'], 'missions': s['missions'],
        'missionCheckpoints': len(mission_cps), 'saveStations': len(saves),
        'triggerBoxes': s['counts'].get('PlayerTriggerBox', 0), 'backstageNodes': s['counts'].get('PathfindingAlienBackstageNode', 0),
        'alienConfigs': s['counts'].get('NPC_AlienConfig', 0), 'displayModels': m['displayModels'],
        'fullBody': [d for d in m['displayModels'] if any(d == x or d.startswith(x + '_') for x in FULLBODY)],
        'missionNumbers': sorted({str(c['parameters']['mission_number']) for c in mission_cps}),
        'issues': s['issues'],
    })
(out / '_index.json').write_text(json.dumps(rows, indent=1), encoding='utf-8')
print('| level | sha256[:16] | doors | pickups | hack | hiding | Joes (heavy) | Alien inst. (backstage) | huggers | humans | missions | mission CPs | save st. | switch targets | arrivals | full-body displays |')
print('|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|')
for r in rows:
    print(f"| {r['level']} | `{r['sha16']}` | {r['doors']} | {r['pickups']} | {r['hack']} | {r['hiding']} | {r['android']} ({r['heavy']}) | "
          f"{r['alien']} ({r['alienBackstage']}) | {r['facehugger']} | {r['human']} | {', '.join(x.split('_')[0] for x in r['missions'])} | "
          f"{r['missionCheckpoints']} | {r['saveStations']} | {', '.join(r['switchTargets'])} | {len(r['arrivals'])} | {', '.join(r['fullBody'])} |")
