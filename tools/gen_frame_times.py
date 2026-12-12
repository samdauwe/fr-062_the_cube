#!/usr/bin/env python3
"""The times of the frame fixtures: tests/data/frame_times.txt, one TimeBeat (16.16 fixed point beats, what wPaintInfo carries) per line.

  gen_frame_times.py [--out tests/data/frame_times.txt] [--seed N]

The production is 504 beats (216 s). The times are: every 16th beat and the instant before it (the clips of the timeline are placed on that grid, so
this is where scenes start and stop), plus random times spread over the whole production, so that every scene is sampled many times.
"""
import argparse, random

ap = argparse.ArgumentParser()
ap.add_argument('--out', default='tests/data/frame_times.txt')
ap.add_argument('--seed', type=int, default=62)
ap.add_argument('--random', type=int, default=330)
a = ap.parse_args()
r = random.Random(a.seed)
times = set()
for b in range(0, 504, 16):
    times.add(b * 65536)
    if b:
        times.add(b * 65536 - 1)
times.add(503 * 65536 + 65535)
for _ in range(a.random):
    times.add(r.randrange(0, 504 * 65536))
times = sorted(times)
with open(a.out, 'w') as f:
    f.write('# TimeBeat (16.16 beats) of the frame fixtures: tools/gen_frame_times.py --seed %d --random %d\n' % (a.seed, a.random))
    f.write('\n'.join(str(t) for t in times) + '\n')
print('%d times -> %s' % (len(times), a.out))
