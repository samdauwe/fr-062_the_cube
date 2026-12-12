#!/usr/bin/env python3
"""Writes tests/data/script_cases_fuzz.txt: random but mostly well-typed scripts for the differential test of include/cube/core/script.h.

  gen_script_cases.py [--count 700] [--seed 62] [--out tests/data/script_cases_fuzz.txt]

The scripts use the variables of the harness (x y float; v float[3]; w float[4]; n int; m int[2]; col colour; time) and avoid what stops the
original (integer division by a variable, `?:`, `!` on floats), so that the original can run every one. Then:
  (cd build/oracle && ./oracle <doc> -scriptcases ../../tests/data/script_cases_fuzz.txt) > tests/data/oracle_cases_fuzz.txt
"""
import argparse, os, random

class G:
    def __init__(s, seed):
        s.r = random.Random(seed)
        s.locals = []

    def pick(s, *items): return s.r.choice(items)

    def flit(s):
        k = s.r.randrange(6)
        if k == 0: return str(s.r.randrange(0, 10)) + '.' + str(s.r.randrange(0, 1000)).rjust(3, '0')
        if k == 1: return '%d.%d' % (s.r.randrange(0, 100), s.r.randrange(0, 100))
        if k == 2: return '%g' % (s.r.uniform(-4, 4))
        if k == 3: return '%de%d' % (s.r.randrange(1, 9), s.r.randrange(-3, 4))
        if k == 4: return 'pi'
        return '0.%d' % s.r.randrange(1, 99999)

    def ilit(s): return str(s.r.randrange(0, 40))

    # types: 'f' float scalar, 'f3', 'f4', 'i', 'i2', 'c'
    def expr(s, t, d=0):
        r = s.r
        leaf = d >= 3 or r.random() < 0.25
        if t == 'f':
            if leaf:
                return s.pick(s.flit(), 'x', 'y', 'time', 'v[%d]' % r.randrange(3), 'w.%s' % r.choice('xyzw'), s.ilit(), 'n', 'm[%d]' % r.randrange(2), *s.locals)
            k = r.randrange(14)
            a, b = s.expr('f', d + 1), s.expr('f', d + 1)
            if k < 4: return '(%s %s %s)' % (a, r.choice('+-*'), b)
            if k == 4: return '(%s / %s)' % (a, s.pick(s.flit(), '2', '3.5', 'y', 'x'))
            if k == 5: return '(%s %% %s)' % (a, s.pick('1', '0.3', '2.5', 'x', 'y'))
            if k == 6: return '-%s' % s.atom('f', d)
            if k == 7: return '%s(%s)' % (r.choice(['sin', 'cos', 'tan', 'atan', 'exp', 'abs', 'sign', 'smoothstep', 'rampup', 'rampdown', 'triangle', 'sin1', 'cos1', 'noise']), a)
            if k == 8: return '%s(%s, %s)' % (r.choice(['min', 'max', 'atan2', 'pulse', 'expease', 'pow']), a if r.random() < 0.7 else 'abs(%s)' % a, b if r.random() < 0.7 else s.flit())
            if k == 9: return 'sqrt(abs(%s))' % a
            if k == 10: return 'log(abs(%s)+1)' % a
            if k == 11: return 'fadeinout(%s,%s,%s,%s)' % (a, s.flit(), s.flit(), s.flit())
            if k == 12: return '%s(%s)' % (r.choice(['length', 'dot']), s.expr('f3', d + 1)) if r.random() < 0.5 else 'dot(%s,%s)' % (s.expr('f3', d + 1), s.expr('f3', d + 1))
            return 'clamp(%s,%s,%s)' % (a, s.flit(), s.flit())
        if t == 'f3':
            if leaf: return s.pick('v', 'w.xyz', 'w.yzw', '[%s,%s,%s]' % (s.flit(), s.flit(), s.flit()))
            k = r.randrange(7)
            if k == 0: return '(%s %s %s)' % (s.expr('f3', d + 1), r.choice('+-*'), s.expr('f3', d + 1))
            if k == 1: return '(%s * %s)' % (s.expr('f3', d + 1), s.expr('f', d + 1))
            if k == 2: return '[%s,%s,%s]' % (s.expr('f', d + 1), s.expr('f', d + 1), s.expr('f', d + 1))
            if k == 3: return 'clamp(%s,%s,%s)' % (s.expr('f3', d + 1), s.flit(), s.flit())
            if k == 4: return 'normalize(%s)' % s.expr('f3', d + 1)
            if k == 5: return 'map(%s,%s,%s)' % (s.expr('f3', d + 1), s.flit(), s.flit())
            return '-%s' % s.atom('f3', d)
        if t == 'f4':
            if leaf: return s.pick('w', 'col', '[v,%s]' % s.flit(), '[%s,v]' % s.flit())
            k = r.randrange(5)
            if k == 0: return '(%s %s %s)' % (s.expr('f4', d + 1), r.choice('+-*'), s.expr('f4', d + 1))
            if k == 1: return '(%s * %s)' % (s.expr('f4', d + 1), s.expr('f', d + 1))
            if k == 2: return '[%s,%s]' % (s.expr('f3', d + 1), s.expr('f', d + 1))
            if k == 3: return 'clamp(%s,%s,%s)' % (s.expr('f4', d + 1), s.flit(), s.flit())
            return '(col * %s)' % s.expr('f', d + 1)
        if t == 'i':
            if leaf: return s.pick(s.ilit(), 'n', 'm[%d]' % r.randrange(2), 'm.x', 'm.y')
            k = r.randrange(9)
            a, b = s.expr('i', d + 1), s.expr('i', d + 1)
            if k < 3: return '(%s %s %s)' % (a, r.choice('+-*'), b)
            if k == 3: return '(%s %s %s)' % (a, r.choice(['&', '|', '^', '<<', '>>', '<<<', '>>>']), s.ilit() if r.random() < .6 else b)
            if k == 4: return '(%s %s %s)' % (a, r.choice(['<', '>', '<=', '>=', '==', '!=']), b)
            if k == 5: return '(%s %s %s)' % (s.expr('f', d + 1), r.choice(['<', '>', '<=', '>=', '==', '!=']), s.expr('f', d + 1))
            if k == 6: return '%s%s' % (r.choice(['!', '?', '-']), s.atom('i', d))
            if k == 7: return 'int(%s)' % s.expr('f', d + 1)
            return '(%s %s %s)' % (a, r.choice(['/', '%']), r.choice(['2', '3', '7', '10']))
        if t == 'c':
            return s.pick('col', '(col * %s)' % s.expr('f', d + 1), '[%s,%s,%s,%s]' % tuple(s.flit() for _ in range(4)))
        if t == 'i2':
            if leaf: return s.pick('m', '[%s,%s]' % (s.ilit(), s.ilit()))
            k = r.randrange(3)
            if k == 0: return '(%s %s %s)' % (s.expr('i2', d + 1), r.choice('+-*'), s.expr('i2', d + 1))
            if k == 1: return '(%s * %s)' % (s.expr('i2', d + 1), s.expr('i', d + 1))
            return '[%s,%s]' % (s.expr('i', d + 1), s.expr('i', d + 1))
        raise ValueError(t)

    def atom(s, t, d):
        e = s.expr(t, d + 1)
        return e if e.startswith('(') or e.replace('.', '').replace('_', '').isalnum() else '(%s)' % e

    def stmt(s, d=0):
        r = s.r
        k = r.randrange(14)
        if k < 5: return 'x = %s;' % s.expr('f')
        if k == 5: return 'y = %s;' % s.expr('f')
        if k == 6: return 'v = %s;' % s.expr(r.choice(['f3', 'f3', 'f']))
        if k == 7: return 'w = %s;' % s.expr(r.choice(['f4', 'f4', 'f']))
        if k == 8: return 'n = %s;' % s.expr('i')
        if k == 9: return 'm = %s;' % s.expr(r.choice(['i2', 'i2', 'i']))
        if k == 10: return 'col = %s;' % s.expr(r.choice(['f4', 'f', 'i', 'c']))
        if k == 11: return '%s = %s;' % (r.choice(['v.x', 'v.y', 'v.z', 'w.w', 'w.x', 'v[1]']), s.expr('f'))
        if k == 12:
            name = 't%d' % len(s.locals)
            if len(s.locals) < 3:
                e = s.expr('f')
                s.locals.append(name)
                return '%s : float = %s;' % (name, e)
            return 'x = %s;' % s.expr('f')
        if d == 0:
            body = ' '.join(s.stmt(1) for _ in range(r.randrange(1, 3)))
            if r.random() < 0.5:
                return 'if (%s) { %s } else { %s }' % (s.expr('i'), body, s.stmt(1))
            return 'n = 0; while (n < %d) { %s n = n+1; }' % (r.randrange(1, 6), body.replace('n = ', 'y = ').replace('n = n', 'y = y'))
        return 'x = %s;' % s.expr('f')

    def script(s):
        s.locals = []
        n = s.r.randrange(1, 6)
        return '\n'.join(s.stmt() for _ in range(n))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--count', type=int, default=700)
    ap.add_argument('--seed', type=int, default=62)
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap.add_argument('--out', default=os.path.join(root, 'tests/data/script_cases_fuzz.txt'))
    a = ap.parse_args()
    g = G(a.seed)
    with open(a.out, 'w') as f:
        f.write('@@ generated by tools/gen_script_cases.py (seed %d): random scripts for the differential test of script.h; see oracle_cases_fuzz.txt\n' % a.seed)
        for _ in range(a.count):
            f.write('@@\n%s\n' % g.script())
    print('wrote', a.out, a.count, 'scripts')

if __name__ == '__main__':
    main()
