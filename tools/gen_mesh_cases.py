#!/usr/bin/env python3
"""Synthetic mesh and BSP cases for the differential test of mesh.h and bsp.h against the original.

  gen_mesh_cases.py [--out tests/data/mesh_cases.txt] [--seed N] [--episodes N]

The file is read by the original (tools/oracle -meshcases, result: tests/data/oracle_meshcases.txt) and by tests/suites/mesh.c. One step per line:
  grid TX TZ SIDES SIZE | cube TX TY TZ SX SY SZ
  selrand SEED                                         vertex and face selections from a fixed generator
  transform SX SY SZ RX RY RZ TX TY TZ SEL | transformex SX SY SZ RX RY RZ TX TY TZ FLAGS SEL
  invert SEL | multiply SX SY SZ RX RY RZ TX TY TZ COUNT FLAGS | setmat SEL CLUSTER MTRL
  save N | load N | add N N...
  bspfrom THICKNESS | bslice MIN MAX PROB SEED MAXSPLITS | bsp2mesh EXPLODE
Floats are hex bit patterns. The values stay where the original is defined (tessellation 1..4096, count 1..1024, TransformEx's colour modes are not
reachable: the vertex has no colour), the sizes stay small so that every step is fast; a case is an episode: a mesh, some operators, sometimes a BSP.
"""
import argparse
import random
import struct


def f(x):
    return '%08x' % struct.unpack('<I', struct.pack('<f', x))[0]


NICE = [0.0, 1.0, -1.0, 0.5, -0.5, 0.25, 2.0, -2.0, 3.0, 0.1, 10.0, 1e-3]


def val(r, lo=-4.0, hi=4.0):
    if r.random() < 0.4:
        return r.choice(NICE)
    return r.uniform(lo, hi)


def scale(r):
    k = r.random()
    if k < 0.08:  # collapsed axes: vertices that share a position, the case the original's tangent lookup mishandles
        v = [1.0, 1.0, 1.0]
        for i in r.sample(range(3), r.randint(1, 3)):
            v[i] = 0.0
        return v
    k = r.random()
    if k < 0.45:
        return [1.0, 1.0, 1.0]
    if k < 0.6:
        s = r.uniform(0.1, 3.0)
        return [s, s, s]
    if k < 0.75:  # a mirror
        v = [r.uniform(0.2, 2.0) for _ in range(3)]
        v[r.randrange(3)] *= -1
        return v
    return [val(r, -3, 3) for _ in range(3)]


def rot(r):
    return [0.0] * 3 if r.random() < 0.35 else [r.choice([0.0, 0.25, 0.5, -0.25, 1.0, r.uniform(-1, 1)]) for _ in range(3)]


def trans(r):
    return [0.0] * 3 if r.random() < 0.3 else [val(r, -5, 5) for _ in range(3)]


def srt(r):
    return ' '.join(f(x) for x in scale(r) + rot(r) + trans(r))


def start(r, out, big):
    t = lambda hi: r.randint(1, hi)
    if r.random() < 0.5:
        hi = 12 if big else 5
        out.append('cube %d %d %d %s' % (t(hi), t(hi), t(hi), ' '.join(f(x) for x in scale(r))))
    else:
        hi = 16 if big else 6
        out.append('grid %d %d %d %s' % (t(hi), t(hi), r.choice([0, 0, 1, 2]), f(r.choice([1.0, 1.0, 2.0, 0.37, 0.0, 17.5]))))


def episode(r, out):
    start(r, out, True)
    saved = set()
    for _ in range(r.randint(1, 7)):
        k = r.random()
        if k < 0.16:
            out.append('selrand %d' % r.getrandbits(31))
        elif k < 0.36:
            out.append('transform %s %d' % (srt(r), r.choice([0, 0, 1, 2, 3])))
        elif k < 0.48:
            flags = r.randint(0, 4) | (r.randint(0, 4) << 4)
            out.append('transformex %s %d %d' % (srt(r), flags, r.randint(0, 7) if r.random() < 0.7 else 0x33 & 7))
        elif k < 0.58:
            out.append('invert %d' % r.randint(0, 3))
        elif k < 0.68:
            c = r.randint(1, 4)
            out.append('multiply %s %d %d' % (srt(r), c, r.randint(0, 1)))
        elif k < 0.80:
            out.append('setmat %d %d %d' % (r.randint(0, 4), r.choice([0, 0, 1, 2, 5]), r.randint(1, 3)))
        elif k < 0.88:
            n = r.randint(0, 3)
            out.append('save %d' % n)
            saved.add(n)
        elif k < 0.96 and saved:
            ins = [r.choice(sorted(saved)) if r.random() < 0.85 else r.choice([-1, 7]) for _ in range(r.randint(1, 3))]
            out.append('add %s' % ' '.join(str(i) for i in ins))
        elif saved:
            out.append('load %d' % r.choice(sorted(saved)))
    if saved and r.random() < 0.5:
        out.append('add %s' % ' '.join(str(i) for i in r.sample(sorted(saved), min(len(saved), r.randint(1, 3)))))
        if r.random() < 0.4:
            out.append('transform %s %d' % (srt(r), 0))


def bsp_episode(r, out):
    # a small mesh, so that the tree and the slicing stay fast
    k = r.random()
    if k < 0.45:
        t = lambda: r.randint(1, 2)
        out.append('cube %d %d %d %s' % (t(), t(), t(), ' '.join(f(x) for x in [r.uniform(0.5, 3), r.uniform(0.5, 3), r.uniform(0.5, 3)])))
    elif k < 0.7:
        out.append('grid %d %d %d %s' % (r.randint(1, 3), r.randint(1, 3), r.choice([0, 1, 2]), f(r.choice([1.0, 2.0, 0.5]))))
    else:  # not convex: cubes that overlap, so that a face plane straddles other faces (the cost of a splitting plane)
        out.append('cube 1 1 1 %s' % ' '.join(f(x) for x in [r.uniform(0.5, 2), r.uniform(0.5, 2), r.uniform(0.5, 2)]))
        rot = [0.0, r.choice([0.0, 0.1, 0.25]), 0.0]
        trans = [r.uniform(0.2, 0.8), r.uniform(0.0, 0.5), r.uniform(0.0, 0.5)]
        out.append('multiply %s %s %s %d 0' % (' '.join(f(x) for x in [1.0, 1.0, 1.0]), ' '.join(f(x) for x in rot), ' '.join(f(x) for x in trans), r.randint(2, 3)))
    if r.random() < 0.4:  # moves some vertices: quads that are no longer planar
        out.append('selrand %d' % r.getrandbits(31))
        out.append('transform %s %d' % (srt(r), 2))
    elif r.random() < 0.3:
        out.append('transform %s %d' % (srt(r), 0))
    out.append('bspfrom %d' % r.choice([3, 3, 3, 2, 4, 1, 5]))
    for _ in range(r.randint(0, 2)):
        mn = r.choice([0.0, 0.0, 0.05, 0.1])
        mx = r.choice([0.1, 0.2, 0.3, 0.5, 1.0])
        out.append('bslice %s %s %s %d %d' % (f(mn), f(mx), f(r.choice([0.0, 0.1, 0.5, 1.0])), r.randint(0, 255), r.choice([1, 5, 50, 500, 3000])))
    out.append('bsp2mesh %s' % f(r.choice([0.0, 0.0, 0.5, 1.0])))
    if r.random() < 0.5:
        out.append('multiply %s %d %d' % (srt(r), r.randint(1, 3), r.randint(0, 1)))
    if r.random() < 0.3:
        out.append('setmat %d %d %d' % (r.choice([0, 3]), 0, r.randint(1, 3)))


def exact_volume_episodes(out):
    # a cell whose volume is exactly the maximum (a power of two edge): "volume >= max" cuts without drawing a probability
    for e in (0.5, 1.0, 2.0, 4.0):
        for seed in (1, 2, 3):
            out += ['cube 1 1 1 %s' % ' '.join(f(e) for _ in range(3)), 'bspfrom 3', 'bslice %s %s %s %d 5000' % (f(0.0), f(e), f(0.1), seed), 'bsp2mesh %s' % f(0.0)]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default='tests/data/mesh_cases.txt')
    ap.add_argument('--seed', type=int, default=62)
    ap.add_argument('--episodes', type=int, default=260)
    ap.add_argument('--bsp-episodes', type=int, default=160)
    a = ap.parse_args()
    r = random.Random(a.seed)
    out = []
    # the production's own chains first, small versions of them
    out += [
        'grid 4 4 2 %s' % f(1.0), 'transformex %s 51 0' % ' '.join(f(x) for x in [1, 1, 1, 0, 0, 0, 0.5, 0.25, 0]),
        'cube 1 1 1 %s' % ' '.join(f(x) for x in [1, 1, 1]), 'bspfrom 3', 'bslice %s %s %s 1 50000' % (f(0.01), f(0.15), f(0.1)), 'bsp2mesh %s' % f(0.0),
    ]
    for _ in range(a.episodes):
        episode(r, out)
    for _ in range(a.bsp_episodes):
        bsp_episode(r, out)
    exact_volume_episodes(out)
    with open(a.out, 'w') as fh:
        fh.write('# mesh and BSP cases: tools/gen_mesh_cases.py --seed %d --episodes %d --bsp-episodes %d (see the header of that file for the format)\n' % (a.seed, a.episodes, a.bsp_episodes))
        fh.write('\n'.join(out) + '\n')
    print('%d steps -> %s' % (len(out), a.out))


if __name__ == '__main__':
    main()
