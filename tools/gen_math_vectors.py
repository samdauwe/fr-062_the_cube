#!/usr/bin/env python3
"""Writes tests/data/math_vectors.txt: correctly rounded reference values (mpmath, 120 bits) for the transcendental functions of
include/cube/core/gfxmath.h, at arguments the production's scripts and generators reach (and some awkward ones).

  gen_math_vectors.py [--out tests/data/math_vectors.txt]      (needs: pip install mpmath)

Line format:  <fn> <hex bits of x> [<hex bits of y>] <hex bits of the correctly rounded double result>
The test (tests/suites/gfxmath.c) allows fdlibm 1 ulp (double) and checks the float wrappers against the float rounding of the exact value:
the float must equal it, except when the exact value is within 2^-30 relative of a float rounding boundary.  Seeded: the file is reproducible.
"""
import argparse, os, random, struct
import mpmath as mp

mp.mp.prec = 120

def hexd(x): return '%016x' % struct.unpack('<Q', struct.pack('<d', x))[0]

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out', default=os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'tests/data/math_vectors.txt'))
    a = ap.parse_args()
    rnd = random.Random(62)
    f32 = lambda v: struct.unpack('<f', struct.pack('<f', v))[0]   # arguments are floats: the scripts compute in binary32
    rows = []
    def add(fn, xs, func, two=False):
        xs = [(f32(float(x[0])), f32(float(x[1]))) if two else f32(float(x)) for x in xs]   # every argument is a binary32 value
        for x in xs:
            if two:
                r = func(mp.mpf(x[0]), mp.mpf(x[1]))
                rows.append('%s %s %s %s' % (fn, hexd(x[0]), hexd(x[1]), hexd(float(r))))
            else:
                r = func(mp.mpf(x))
                rows.append('%s %s %s' % (fn, hexd(x), hexd(float(r))))
    ang = [f32(rnd.uniform(-200, 200)) for _ in range(500)] + [f32(k * 0.001) for k in range(-1000, 1000, 7)] + [f32(mp.pi * k / 8) for k in range(-40, 41)]
    ang += [1e-8, 1e-5, 0.5, 1.5707964, 3.1415927, 6.2831855, 100.0, 1e4, 1e5, 1e6, 12345.678, 0.0]
    add('sin', ang, mp.sin)
    add('cos', ang, mp.cos)
    tans = [x for x in ang if abs(mp.cos(x)) > 1e-3]
    add('tan', tans, mp.tan)
    add('exp', [f32(rnd.uniform(-12, 12)) for _ in range(300)] + [f32(k / 16) for k in range(-80, 80)] + [0.0, 1.0, -1.0, 88.0, -88.0, 700.0], mp.exp)
    add('log', [f32(rnd.uniform(1e-3, 100)) for _ in range(300)] + [f32(2 ** (k / 4)) for k in range(-40, 40)] + [1.0, 0.5, 2.0, 10.0, 1e-30, 1e30], mp.log)
    add('atan', [f32(rnd.uniform(-20, 20)) for _ in range(300)] + [f32(k / 8) for k in range(-64, 65)] + [1e-9, 1e9, 0.4375, 0.6875, 1.1875, 2.4375], mp.atan)
    pairs = [(f32(rnd.uniform(-10, 10)), f32(rnd.uniform(-10, 10))) for _ in range(300)] + [(1.0, 1.0), (1.0, -1.0), (-1.0, -1.0), (-1.0, 1.0), (0.0, 1.0), (0.0, -1.0), (1.0, 0.0), (-1.0, 0.0), (3.0, 4.0)]
    add('atan2', pairs, lambda y, x: mp.atan2(y, x), two=True)
    pw = [(f32(rnd.uniform(0.01, 10)), f32(rnd.uniform(-3, 3))) for _ in range(300)] + [(2.0, 0.5), (2.0, 10.0), (10.0, -2.0), (0.5, 0.5), (3.0, 3.0), (1.5, 2.5)]
    add('pow', pw, lambda x, y: mp.power(x, y), two=True)
    with open(a.out, 'w') as f:
        f.write('# Correctly rounded references (mpmath) for gfxmath.h. Regenerate: tools/gen_math_vectors.py\n')
        f.write('\n'.join(rows) + '\n')
    print('wrote', a.out, len(rows), 'vectors')

if __name__ == '__main__':
    main()
