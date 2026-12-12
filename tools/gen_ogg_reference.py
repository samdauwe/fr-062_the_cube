#!/usr/bin/env python3
"""Writes tests/data/ogg_reference.txt: what an independent decoder (ffmpeg's Vorbis decoder) makes of the production's soundtrack.

The `audio` suite decodes the same Ogg with stb_vorbis (include/cube/audio/ogg.h) and compares: the length, the sum of |x| and the peak of
every second of each channel, and a few samples (the alignment). Not the same decoder, so the comparison has a tolerance; it catches a
wrong length, a skipped or repeated packet, a swapped channel, a shifted stream.

  tools/gen_ogg_reference.py [assets/fr-062.pak] [tests/data/ogg_reference.txt]      needs ffmpeg, numpy
"""
import os
import subprocess
import sys

import numpy as np

root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(root, "tools"))
pak = sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "assets", "fr-062.pak")
out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(root, "tests", "data", "ogg_reference.txt")

import importlib.util
spec = importlib.util.spec_from_file_location("pak_extract_lib", os.path.join(root, "tools", "pak_extract.py"))
src = open(os.path.join(root, "tools", "pak_extract.py")).read().replace("\nmain()\n", "\n")
ns = {"__name__": "pak_extract_lib"}
exec(compile(src, "pak_extract.py", "exec"), ns)
data = open(pak, "rb").read()
ogg = None
for name, fo, ps, os_ in ns["parse_pak"](data):
    if name.endswith(".ogg"):
        ogg = data[fo:fo + os_]
assert ogg, "no .ogg in the package"

pcm = subprocess.run(["ffmpeg", "-v", "error", "-i", "pipe:0", "-f", "f32le", "-ac", "2", "-ar", "44100", "pipe:1"], input=ogg, capture_output=True, check=True).stdout
x = np.frombuffer(pcm, dtype="<f4").reshape(-1, 2)
n = len(x)
lines = ["# the soundtrack as ffmpeg's Vorbis decoder makes it (tools/gen_ogg_reference.py): frames, then per block of 44100 frames the sum of |x| and the peak of each channel,",
         "# then spot samples. The audio suite compares stb_vorbis's decode with a tolerance (two decoders)."]
lines.append("frames %d rate 44100" % n)
for b in range(0, n, 44100):
    blk = np.abs(x[b:b + 44100].astype(np.float64))
    lines.append("block %d %.6f %.6f %.6f %.6f" % (b // 44100, blk[:, 0].sum(), blk[:, 1].sum(), blk[:, 0].max(), blk[:, 1].max()))
for f in [0, 1, 2, 1000, 44100, 441000, 2205000, 4410000, 7000000, n - 2, n - 1]:
    lines.append("sample %d %.7f %.7f" % (f, x[f, 0], x[f, 1]))
open(out, "w").write("\n".join(lines) + "\n")
print("%d frames, %d lines -> %s" % (n, len(lines), out))
