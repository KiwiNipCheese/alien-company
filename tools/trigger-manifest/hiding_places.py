"""Every hiding place of the session levels, and whether src/game/player_hiding_match.h finds it.

A place is an instance of Hiding_Door (publishes HidingPosHigh, starts branch High) or Hiding_Trolley (HidingPosLow, LowMoFo). Its anchor is
put into the frame of every place of its kind: exactly one of them, itself, may have it at the authored offset. --check: exit 1 otherwise, or
when another composite publishes a hiding position. Reads tools/level-manifest/build/entities/<LEVEL>.jsonl (run_all.ps1)."""
import collections, json, math, os, re, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import generate as g
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DOOR, TROLLEY = 'DDDD5236', '948F048F'
KIND = {DOOR: ('High', (.749681, 1.5, .5)), TROLLEY: ('Low', (.00791883, 1.03096, .331763))}
def rot(e):
    x, y, z = (math.radians(v) for v in e)
    Rx = [[1,0,0],[0,math.cos(x),-math.sin(x)],[0,math.sin(x),math.cos(x)]]
    Ry = [[math.cos(y),0,math.sin(y)],[0,1,0],[-math.sin(y),0,math.cos(y)]]
    Rz = [[math.cos(z),-math.sin(z),0],[math.sin(z),math.cos(z),0],[0,0,1]]
    return mul(Ry, mul(Rx, Rz))
def mul(A,B): return [[sum(A[i][k]*B[k][j] for k in range(3)) for j in range(3)] for i in range(3)]
def app(A,v): return [sum(A[i][k]*v[k] for k in range(3)) for i in range(3)]
def tapp(A,v): return [sum(A[k][i]*v[k] for k in range(3)) for i in range(3)]
def params(e): return dict(e['params'].items() if isinstance(e['params'], dict) else e['params'])


def main():
    text = open(os.path.join(ROOT, 'src', 'game', 'player_hiding_match.h'), encoding='utf-8').read()
    for _, (branch, local) in KIND.items():       # the header holds the offsets judged here
        assert ', '.join('%gf' % v for v in local).replace('0.', '.').replace('1.5f', '1.5f') in text.replace('0.', '.'), local
    pol = json.load(open(os.path.join(ROOT, 'tools', 'level-manifest', 'policy.json'), encoding='utf-8'))
    levels = sorted(k for k, v in pol.get('levels', pol).items() if isinstance(v, dict) and v.get('session'))
    total, bad = collections.Counter(), 0
    print('%-20s %6s %9s %8s %6s' % ('level', 'places', 'cupboards', 'trolleys', 'found'))
    for lv in levels:
        c = g.load(os.path.join(g.EXPORTS, lv + '.jsonl'))
        paths, places = g.instance_paths(c), []
        others = [comp['name'] for cid, comp in c.items() if cid not in KIND and 'Hiding_logic_common' not in comp['name'] and
                  any('HidingPos' in json.dumps(params(e)) for e in comp['ents'].values())]
        for cid in KIND:
            for p in paths.get(cid, []):
                R, T, comp = [[1, 0, 0], [0, 1, 0], [0, 0, 1]], [0, 0, 0], c.root
                for _, i in p:
                    e = c[comp]['ents'][i]
                    t = params(e).get('position')
                    n = [float(x) for x in re.findall(r'-?\d+\.?\d*(?:E[-+]?\d+)?', str(t[-1]))][:6] if t else []
                    if len(n) == 6:
                        T, R = [a + b for a, b in zip(T, app(R, n[:3]))], mul(R, rot(n[3:]))
                    comp = e['func']
                places.append((cid, R, T, [a + b for a, b in zip(T, app(R, KIND[cid][1]))]))
        found = 0
        for k, (cid, _, _, marker) in enumerate(places):
            found += [j for j, (other, R, T, _) in enumerate(places) if other == cid and
                      math.dist(tapp(R, [a - b for a, b in zip(marker, T)]), KIND[cid][1]) < .1] == [k]
        doors = sum(p[0] == DOOR for p in places)
        print('%-20s %6d %9d %8d %6d%s' % (lv, len(places), doors, len(places) - doors, found, '  other publishers: %s' % others if others else ''))
        total.update(places=len(places), found=found)
        bad += len(places) - found + len(others)
    print('%d levels, %d places, %d found exactly once' % (len(levels), total['places'], total['found']))
    return 1 if bad and '--check' in sys.argv else 0


if __name__ == '__main__':
    sys.exit(main())
