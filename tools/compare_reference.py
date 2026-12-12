#!/usr/bin/env python3
"""Compares the player's pictures with stills of the original production (tests/data/reference/demo_tNNNs.png).

The stills were taken from a recording of the original executable running under Wine, and are named after the time on the recording. For every
still the player renders the picture at the demo time of that frame (the recording clock is video = 1.00008 * demo + 2.102 s, and the capture shows the
demo about CAPTURE_LAG seconds late), the picture is scaled down to the size of the still and the two are compared:

  * SSIM of the luminance (the usual 11x11 Gaussian window, sigma 1.5, K1 0.01, K2 0.03);
  * the same with both pictures blurred (the recording is compressed video, its fine detail is soft);
  * PSNR of the three colour channels, and the mean colour of both (a shift of the whole picture, which the SSIM does not show).

The thresholds are per still, set below the measured values (doc/REFERENCE.md lists the known differences). Exit status 1 when a still is below its
threshold, 77 when numpy/scipy/Pillow or an OpenGL ES 3 context is missing.

  tools/compare_reference.py --player build/release/cube [--out build/compare] [--sheet] [--only 7,27]

Needs numpy, scipy and Pillow (test tools only; the player has no such dependency).
"""
import argparse
import json
import os
import subprocess
import sys

try:
    import numpy as np
    from PIL import Image
    from scipy.ndimage import gaussian_filter
except ImportError as e:
    print("compare_reference: %s: skipped" % e, file=sys.stderr)
    sys.exit(77)

# Measured over the 13 stills at 640x360 (raw 0.67 .. 0.99, mean 0.88; blurred 0.85 .. 1.00, mean 0.95). The two stills of the 30 s and 36 s scenes (the sphere-slicer grids) are lower, because the
# recording's ambient occlusion there is not what the original's shaders produce (`--z-solid-slicer` reproduces the recording).
STILL_MIN = 0.75
MEAN_MIN = 0.85
BLUR_STILL_MIN = 0.82
BLUR_MEAN_MIN = 0.94
STILL_EXCEPTIONS = {30: 0.78, 36: 0.62}

BLUR_SIGMA = 2.0
STILLS = [7, 20, 27, 30, 36, 48, 68, 89, 115, 140, 168, 195, 212]
ALIGN_SCALE = 1.00008
CAPTURE_LAG = 0.045


def luma(img):
    a = np.asarray(img.convert("RGB"), dtype=np.float64)
    return 0.299 * a[..., 0] + 0.587 * a[..., 1] + 0.114 * a[..., 2]


def blur_luma(img, sigma):
    return gaussian_filter(luma(img), sigma)


def ssim(a, b):
    """Mean SSIM of two equally sized luminance images (Wang et al. 2004, Gaussian window)."""
    c1, c2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2
    mu_a, mu_b = gaussian_filter(a, 1.5, truncate=3.5), gaussian_filter(b, 1.5, truncate=3.5)
    saa = gaussian_filter(a * a, 1.5, truncate=3.5) - mu_a * mu_a
    sbb = gaussian_filter(b * b, 1.5, truncate=3.5) - mu_b * mu_b
    sab = gaussian_filter(a * b, 1.5, truncate=3.5) - mu_a * mu_b
    s = ((2 * mu_a * mu_b + c1) * (2 * sab + c2)) / ((mu_a ** 2 + mu_b ** 2 + c1) * (saa + sbb + c2))
    return float(s.mean())


def psnr(a, b):
    mse = float(np.mean((np.asarray(a.convert("RGB"), dtype=np.float64) - np.asarray(b.convert("RGB"), dtype=np.float64)) ** 2))
    return 99.0 if mse == 0 else 10 * np.log10(255.0 ** 2 / mse)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.dirname(here)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--player", default=os.path.join(root, "build", "release", "cube"))
    ap.add_argument("--ref", default=os.path.join(root, "tests", "data", "reference"))
    ap.add_argument("--out", default=os.path.join(root, "build", "compare"))
    ap.add_argument("--only", default="", help="comma separated demo seconds")
    ap.add_argument("--sheet", action="store_true", help="write sheet_<t>.png (reference | port) for every still")
    ap.add_argument("--lag", type=float, default=CAPTURE_LAG, help="seconds the capture is late (default %.3f)" % CAPTURE_LAG)
    args = ap.parse_args()

    stills = [int(x) for x in args.only.split(",") if x] or STILLS
    thr = dict(STILL_EXCEPTIONS)
    os.makedirs(args.out, exist_ok=True)
    env = dict(os.environ)
    # a context without a display first (the offscreen driver), then the machine's own; none: the comparison cannot run here
    for drv in ("offscreen", ""):
        env2 = dict(os.environ)
        if drv:
            env2["SDL_VIDEODRIVER"] = drv
        if subprocess.run([args.player, "--gl-info"], capture_output=True, env=env2).returncode == 0:
            env = env2
            break
    else:
        print("compare_reference: no OpenGL ES 3 context here: skipped", file=sys.stderr)
        return 77
    rows = []
    failed = 0
    for t in stills:
        ours = os.path.join(args.out, "port_t%03ds.ppm" % t)
        cmd = [args.player, "--smoke", "--time", "%.5f" % (t / ALIGN_SCALE + args.lag), "--picture", ours]
        r = subprocess.run(cmd, capture_output=True, text=True, env=env)
        if r.returncode != 0:
            print("the player failed for t=%d:\n%s%s" % (t, r.stdout, r.stderr))
            failed += 1
            continue
        ref = Image.open(os.path.join(args.ref, "demo_t%03ds.png" % t)).convert("RGB")
        port = Image.open(ours).convert("RGB")
        if port.size != ref.size:
            port = port.resize(ref.size, Image.LANCZOS)
        s = ssim(luma(ref), luma(port))
        s2 = ssim(blur_luma(ref, BLUR_SIGMA), blur_luma(port, BLUR_SIGMA))
        p = psnr(ref, port)
        mr, mp = np.asarray(ref, dtype=np.float64).mean(axis=(0, 1)), np.asarray(port, dtype=np.float64).mean(axis=(0, 1))
        limit = thr.get(t, STILL_MIN)
        ok = s >= limit and s2 >= BLUR_STILL_MIN
        failed += 0 if ok else 1
        rows.append({"t": t, "ssim": round(s, 4), "ssim_blur": round(s2, 4), "psnr": round(p, 2), "mean_ref": [round(x, 1) for x in mr], "mean_port": [round(x, 1) for x in mp], "threshold": limit, "ok": ok})
        print("t=%3d  SSIM %.4f  blurred %.4f  PSNR %5.2f dB  mean ref (%5.1f %5.1f %5.1f) port (%5.1f %5.1f %5.1f)  threshold %.2f  %s" %
              (t, s, s2, p, *mr, *mp, limit, "ok" if ok else "BELOW"))
        if args.sheet:
            w, h = ref.size[0] // 2, ref.size[1] // 2
            sheet = Image.new("RGB", (w * 2, h))
            sheet.paste(ref.resize((w, h)), (0, 0))
            sheet.paste(port.resize((w, h)), (w, 0))
            sheet.save(os.path.join(args.out, "sheet_t%03ds.png" % t))
    if rows:
        mean = sum(r["ssim"] for r in rows) / len(rows)
        print("mean SSIM %.4f over %d stills (at least %.2f), %.4f with both blurred by sigma %.0f (structure); %d below their threshold" %
              (mean, len(rows), MEAN_MIN, sum(r["ssim_blur"] for r in rows) / len(rows), BLUR_SIGMA, failed))
        if len(rows) == len(STILLS) and (mean < MEAN_MIN or sum(r["ssim_blur"] for r in rows) / len(rows) < BLUR_MEAN_MIN):
            failed += 1
        with open(os.path.join(args.out, "report.json"), "w") as f:
            json.dump(rows, f, indent=1)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
