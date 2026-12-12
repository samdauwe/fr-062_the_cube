#!/usr/bin/env python3
"""Float bit patterns for the differential test of matgen.h's "%f" (Altona's sFormatString / sFloatInfo): tests/data/floatfmt_cases.txt, one 8-digit hex number per line.

The original prints a float with 9 digits made by FloatToAscii and rounds them when it writes 7 (5 decimals, one fewer for a negative number). The digits come
from a fixed-point loop whose rounding is not exact, so the text of a value close to a rounding boundary depends on the loop's details (the half-digit bias of the
mantissa, the scaling steps). Random values rarely sit there (0.25 percent do), so the cases are: the constants a material is likely to print (decimal numbers with
1 to 5 places, the values of the production's documents), random values spread over 10^-4 .. 10^6 in both signs, powers of two and their neighbours, and 3000 values
found here (a port of the digit loop) where the digits change with a different half-digit bias: the ones a wrong loop gets wrong.

  tools/gen_floatfmt_cases.py > tests/data/floatfmt_cases.txt
  (cd build/oracle && ./oracle <fr-062_merged2.wz4 unpacked by tools/pak_extract.py> -floatfmt ../../tests/data/floatfmt_cases.txt > ../../tests/data/oracle_floatfmt.txt)
"""
import random
import struct
import sys


def bits(f):
    return struct.unpack('<I', struct.pack('<f', f))[0]


def digits(fu, bias):
    """FloatToAscii(fu, 9) with the half-digit bias at 1 << (28 - bias); returns (digits, exponent) for normal numbers."""
    e2 = (fu >> 23) & 0xff
    man = fu & 0x7fffff
    shift = 28
    man |= 0x800000
    man = (man << (shift - 23)) & 0xffffffff
    man = (man + (1 << (shift - bias))) & 0xffffffff
    e2 -= 127
    e10 = 0
    while e2 <= -10:
        man = (man * (1000 * (1 << 6))) >> 16
        e10 -= 3
        e2 += 10
        if man < (1 << shift):
            man = (man * 10) & 0xffffffff
            e10 -= 1
    while e2 <= -1:
        if man < (1 << (shift + 1)):
            man = (man * 5) & 0xffffffff
            e10 -= 1
        else:
            man >>= 1
        e2 += 1
    while e2 >= 10:
        man = (man * 1024) // 1000
        e10 += 3
        e2 -= 10
        if man >= (10 << shift):
            man //= 10
            e10 += 1
    while e2 >= 1:
        if man >= (5 << shift):
            man //= 5
            e10 += 1
        else:
            man = (man << 1) & 0xffffffff
        e2 -= 1
    out = ''
    for _ in range(9):
        out += chr(ord('0') + (man >> shift))
        man &= (1 << shift) - 1
        man = (man << 3) + (man << 1)
    return out, e10


def main():
    rnd = random.Random(62)
    out = []
    # decimal constants
    for places in range(0, 6):
        for _ in range(500):
            v = round(rnd.uniform(-2000, 2000), places)
            out.append(bits(v))
    for v in (0.0, -0.0, 1.0, -1.0, 0.5, 0.2, 0.25, 0.1, 0.01, 0.001, 0.0001, 0.00001, 32.0, 128.0, 1024.0, 99999.0, 100000.0, 123456.0, 1e6, 6.2831855, 3.1415927, 255.0 / 255.0):
        out.append(bits(v))
        out.append(bits(-v))
    # random over the decades
    for _ in range(4000):
        v = rnd.uniform(1.0, 9.99999) * 10 ** rnd.randint(-4, 5) * rnd.choice((1, -1))
        out.append(bits(v))
    # powers of two and neighbours
    for e in range(-14, 21):
        b = bits(2.0 ** e)
        out += [b - 1, b, b + 1]
    # values where the digits depend on the loop's rounding
    found = 0
    while found < 3000:
        v = rnd.uniform(1.0, 9.99999) * 10 ** rnd.randint(-4, 5) * rnd.choice((1, -1))
        u = bits(v)
        a, ea = digits(u, 24)
        b, eb = digits(u, 25)
        if (a, ea) != (b, eb) and a[:8] != b[:8]:
            out.append(u)
            found += 1
    seen = set()
    for u in out:
        if u not in seen:
            seen.add(u)
            sys.stdout.write('%08x\n' % u)


if __name__ == '__main__':
    main()
