"""Profile the C++ view-quality check (build/cv-quality) over real frames and
list the frames each rule would flag, so thresholds are set by looking.

usage: python3 tools/train/calibrate_quality.py [--n 3000] > eval/quality_calibration.json
Then eyeball the listed paths (contact sheet: ffmpeg xstack) before changing
QualityConfig in src/core/quality.h.
"""
import argparse
import glob
import json
import os
import random
import subprocess

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--n", type=int, default=3000)
    args = ap.parse_args()
    random.seed(0)
    paths = random.sample(sorted(glob.glob(os.path.join(ROOT, "data/endoscapes/train/*.jpg"))), args.n)
    paths += sorted(glob.glob(os.path.join(ROOT, "data/sages/test/*/*.jpg")))[:1500]
    out = subprocess.run([os.path.join(ROOT, "build/cv-quality")], input="\n".join(paths), capture_output=True,
                         text=True).stdout.strip().split("\n")[1:]
    rows = [dict(zip(["path", "luma", "contrast", "sharpness", "haze", "glare", "flags"], l.split(","))) for l in out]
    flagged = {name: [r["path"] for r in rows if int(r["flags"]) & bit]
               for name, bit in (("dark", 1), ("smoke", 2), ("blur", 4))}
    rep = dict(frames=len(rows), flagged_counts={k: len(v) for k, v in flagged.items()},
               flagged_rate={k: len(v) / len(rows) for k, v in flagged.items()},
               smoke_examples=[os.path.relpath(p, ROOT) for p in flagged["smoke"][:20]])
    print(json.dumps(rep, indent=1))


if __name__ == "__main__":
    main()
