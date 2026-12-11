"""Build data/index.csv: one row per labelled image, with its split.

Splits are by video/clip, never by frame:
  Endoscapes-CVS201  official train / val / test (120 / 41 / 40 videos)
  SAGES CVS 2024     official train -> train (85%) / val (15%) by clip hash;
                     official test (300 clips) is held out entirely
  Cholec80 (tools)   12 videos train (2 of them val), 3 videos held out (39, 46, 56)
CVS targets are the mean of the three raters (soft); NaN where a source has
no such label. Tool targets exist only for Cholec80.
"""
import csv
import glob
import hashlib
import json
import math
import os
import random

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data")
NAN = float("nan")
# Validation videos for the instrument head. 12 and 21 are planned; until they
# finish downloading, video 28 stands in (set CLEARVIEW_CHOLEC_VAL to override).
CHOLEC_VAL = {int(v) for v in os.environ.get("CLEARVIEW_CHOLEC_VAL", "28").split(",")}
CHOLEC_TEST = {39, 46, 56}


# Endoscapes sequences stop before the first clip or cut. Frames more than this
# long before a video's last frame are labelled "no clip applier, no scissors":
# a weak label, but it gives the instrument head negatives from other hospitals'
# footage so it does not learn "anything that is not Cholec80 is a clip".
ENDO_TOOL_FREE_BEFORE_END_FRAMES = 30 * 25


def endoscapes():
    rows = []
    for split in ("train", "val", "test"):
        ann = json.load(open(os.path.join(ROOT, "endoscapes", split, "annotation_ds_coco.json")))
        last = {}
        for im in ann["images"]:
            fr = int(im["file_name"].split("_")[1].split(".")[0])
            last[im["video_id"]] = max(last.get(im["video_id"], 0), fr)
        for im in ann["images"]:
            fr = int(im["file_name"].split("_")[1].split(".")[0])
            tool = 0.0 if fr < last[im["video_id"]] - ENDO_TOOL_FREE_BEFORE_END_FRAMES else NAN
            p = os.path.join("endoscapes", split, im["file_name"])
            if not os.path.exists(os.path.join(ROOT, p)):
                continue
            c1, c2, c3 = im["ds"]
            rows.append(dict(path=p, source="endoscapes", split=split, video=f"e{im['video_id']}",
                             c1=c1, c2=c2, c3=c3, clipper=tool, scissors=tool))
    return rows


def sages():
    rows = []
    for split in ("train", "test"):
        for d in sorted(glob.glob(os.path.join(ROOT, "sages", split, "*", "DONE"))):
            d = os.path.dirname(d)
            cid = os.path.basename(d)
            if split == "train":
                h = int(hashlib.sha1(cid.encode()).hexdigest(), 16) % 100
                s = "val" if h < 15 else "train"
            else:
                s = "test"
            with open(os.path.join(d, "frame.csv")) as f:
                for r in csv.DictReader(f):
                    p = os.path.join("sages", split, cid, f"{r['frame_id']}.jpg")
                    if not os.path.exists(os.path.join(ROOT, p)):
                        continue
                    c = [sum(int(r[f"c{k}_rater{j}"]) for j in (1, 2, 3)) / 3 for k in (1, 2, 3)]
                    rows.append(dict(path=p, source="sages", split=s, video=f"s{cid[:8]}",
                                     c1=c[0], c2=c[1], c3=c[2], clipper=NAN, scissors=NAN))
    return rows


def cholec80(neg_keep=0.25, seed=0):
    rng = random.Random(seed)
    rows = []
    for done in sorted(glob.glob(os.path.join(ROOT, "cholec80", "frames", "video*", "DONE"))):
        d = os.path.dirname(done)
        tag = os.path.basename(d)
        v = int(tag[5:])
        split = "test" if v in CHOLEC_TEST else ("val" if v in CHOLEC_VAL else "train")
        tools = open(os.path.join(ROOT, "cholec80", "tool_annotations", f"{tag}-tool.txt")).read().split("\n")[1:]
        phases = {}
        for line in open(os.path.join(ROOT, "cholec80", "phase_annotations", f"{tag}-phase.txt")).read().split("\n")[1:]:
            if line:
                fr, ph = line.split("\t")
                phases[int(fr)] = ph
        for line in tools:
            if not line:
                continue
            f = line.split("\t")
            fr = int(f[0])
            sec = fr // 25
            p = os.path.join("cholec80", "frames", tag, f"{sec:05d}.jpg")
            if not os.path.exists(os.path.join(ROOT, p)):
                continue
            scissors, clipper = int(f[4]), int(f[5])
            phase = phases.get(fr, "")
            # Keep every positive, every frame near the clipping phase, and a sample of the rest.
            # Held-out videos keep everything so their numbers are not flattered.
            keep = split == "test" or clipper or scissors or phase in ("CalotTriangleDissection", "ClippingCutting") \
                or rng.random() < neg_keep
            if keep:
                rows.append(dict(path=p, source="cholec80", split=split, video=f"c{v}",
                                 c1=NAN, c2=NAN, c3=NAN, clipper=clipper, scissors=scissors))
    return rows


def main():
    rows = endoscapes() + sages() + cholec80()
    out = os.path.join(ROOT, "index.csv")
    with open(out, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    from collections import Counter
    c = Counter((r["source"], r["split"]) for r in rows)
    for k in sorted(c):
        print(k, c[k])
    pos = Counter((r["split"], "clipper") for r in rows if r["clipper"] == 1)
    pos.update((r["split"], "scissors") for r in rows if r["scissors"] == 1)
    print(dict(pos))
    print("wrote", out, len(rows))
    assert not any(isinstance(r["c1"], float) and math.isinf(r["c1"]) for r in rows)


if __name__ == "__main__":
    main()
