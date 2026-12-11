"""Recall and false alarms of the view check (src/core/quality.cpp).

There is no labelled smoke/blur set for these datasets, so labels are made by
degrading real frames in known ways (the same recipes as the fault probes):
gaussian blur, a white-grey smoke veil over the whole frame, over the left
half, or round the edge only, and darkening. Originals are the negatives,
plus a large sample of untouched real frames for the false-alarm rate.

  gen   --split val|test N   write degraded copies of N frames to data/viewcheck/<split>/
  score --split val|test     run build/cv-quality on them and report per recipe

Thresholds are tuned on the val set (Endoscapes val videos); the test set
(Endoscapes test videos) is scored once for the README.
"""
import argparse
import csv
import glob
import json
import os
import random
import subprocess

import numpy as np
from PIL import Image, ImageFilter

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
SMOKE = np.array([235, 230, 225], dtype=np.float32)
MUST_FLAG = {"blur4": 4, "blur8": 4, "smoke0.6": 2, "smoke0.8": 2, "halfsmoke0.8": 2, "dark0.2": 1}
OPTIONAL = ["blur2", "smoke0.4", "dark0.35", "edgesmoke0.9"]


def veil(a, alpha, mask=None):
    m = np.ones(a.shape[:2], np.float32) if mask is None else mask
    m = (m * alpha)[..., None]
    return a * (1 - m) + SMOKE * m


def recipes(im):
    a = np.asarray(im).astype(np.float32)
    h, w = a.shape[:2]
    out = {"orig": im}
    for s in (2, 4, 8):
        out[f"blur{s}"] = im.filter(ImageFilter.GaussianBlur(radius=s))
    for al in (0.4, 0.6, 0.8):
        out[f"smoke{al}"] = veil(a, al)
    half = np.zeros((h, w), np.float32)
    half[:, : w // 2] = 1
    out["halfsmoke0.8"] = veil(a, 0.8, half)
    edge = np.ones((h, w), np.float32)
    edge[int(h * 0.2):int(h * 0.8), int(w * 0.2):int(w * 0.8)] = 0
    out["edgesmoke0.9"] = veil(a, 0.9, edge)
    for d in (0.2, 0.35):
        out[f"dark{d}"] = a * d
    return {k: (v if isinstance(v, Image.Image) else Image.fromarray(np.clip(v, 0, 255).astype(np.uint8)))
            for k, v in out.items()}


def gen(split, n):
    frames = sorted(glob.glob(os.path.join(ROOT, "data/endoscapes", split, "*.jpg")))
    random.Random(1).shuffle(frames)
    out = os.path.join(ROOT, "data/viewcheck", split)
    os.makedirs(out, exist_ok=True)
    for i, f in enumerate(frames[:n]):
        for k, im in recipes(Image.open(f).convert("RGB")).items():
            im.save(os.path.join(out, f"{i:03d}_{k}.png"))


def run_quality(paths):
    res = subprocess.run([os.path.join(ROOT, "build/cv-quality")], input="\n".join(paths), capture_output=True,
                         text=True).stdout
    return list(csv.DictReader(res.splitlines()))


def score(split):
    paths = sorted(glob.glob(os.path.join(ROOT, "data/viewcheck", split, "*.png")))
    rows = run_quality(paths)
    by = {}
    for r in rows:
        kind = os.path.basename(r["path"]).split("_", 1)[1][:-4]
        by.setdefault(kind, []).append(r)
    rep = {"split": split, "frames": len(by.get("orig", []))}
    for kind, rs in sorted(by.items()):
        rep[kind] = dict(flagged=sum(1 for r in rs if int(r["flags"]) & MUST_FLAG.get(kind, 7)), n=len(rs))
    # Untouched real frames from the same split, for the false-alarm rate.
    real = sorted(glob.glob(os.path.join(ROOT, "data/endoscapes", split, "*.jpg")))
    random.Random(2).shuffle(real)
    rr = run_quality(real[:1500])
    rep["real_frames"] = dict(n=len(rr), dark=sum(int(r["flags"]) & 1 > 0 for r in rr),
                              smoke=sum(int(r["flags"]) & 2 > 0 for r in rr), blur=sum(int(r["flags"]) & 4 > 0 for r in rr))
    print(json.dumps(rep, indent=1))
    json.dump(rep, open(os.path.join(ROOT, "eval", f"view_check_{split}.json"), "w"), indent=1)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["gen", "score"])
    ap.add_argument("--split", default="val")
    ap.add_argument("n", nargs="?", type=int, default=60)
    a = ap.parse_args()
    gen(a.split, a.n) if a.cmd == "gen" else score(a.split)
