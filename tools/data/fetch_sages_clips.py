"""Download whole SAGES CVS 2024 clips (90 s mp4) for gate-level replays.

  --demo            the one test clip the end-to-end test plays (data/demo/)
  --split val N     N validation clips (SAGES train clips whose id hashes into
                    our 15% validation split, see tools/train/build_index.py);
                    used to tune the gate's timing, never for reporting
  --split test N    N test clips, scored once for the README

Clips land in data/sages_clips/<split>/<id>.mp4 with frame.csv beside them.
CC BY-NC 4.0: https://huggingface.co/datasets/CAMMA-public/SAGES_CVS_Challenge_2024
"""
import argparse
import hashlib
import os
import shutil

from huggingface_hub import HfApi, hf_hub_download

REPO = "CAMMA-public/SAGES_CVS_Challenge_2024"
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data")
DEMO = "144fef8d-eaed-48ac-ba3b-a7a214e95f42"


def get(path, dst):
    if os.path.exists(dst):
        return
    p = hf_hub_download(REPO, path, repo_type="dataset")
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    shutil.copyfile(p, dst + ".tmp")
    os.replace(dst + ".tmp", dst)


def is_val(cid):
    return int(hashlib.sha1(cid.encode()).hexdigest(), 16) % 100 < 15


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--demo", action="store_true")
    ap.add_argument("--split", choices=["val", "test"])
    ap.add_argument("n", nargs="?", type=int, default=12)
    a = ap.parse_args()
    if a.demo:
        get(f"test/videos/{DEMO}.mp4", os.path.join(ROOT, "demo", f"{DEMO}.mp4"))
        get(f"test/labels/{DEMO}/frame.csv", os.path.join(ROOT, "demo", f"{DEMO}.frame.csv"))
        print("demo clip in data/demo/")
        return
    src = "train" if a.split == "val" else "test"
    ids = sorted(os.path.basename(f.path)[:-4] for f in HfApi().list_repo_tree(
        REPO, repo_type="dataset", path_in_repo=f"{src}/videos") if f.path.endswith(".mp4"))
    if a.split == "val":
        ids = [c for c in ids if is_val(c)]
    # Deterministic pick spread across the list.
    step = max(1, len(ids) // a.n)
    pick = ids[::step][:a.n]
    for cid in pick:
        out = os.path.join(ROOT, "sages_clips", a.split)
        get(f"{src}/videos/{cid}.mp4", os.path.join(out, f"{cid}.mp4"))
        get(f"{src}/labels/{cid}/frame.csv", os.path.join(out, f"{cid}.frame.csv"))
        print(a.split, cid, flush=True)


if __name__ == "__main__":
    main()
