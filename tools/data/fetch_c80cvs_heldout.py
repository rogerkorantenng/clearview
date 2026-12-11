"""Held-out Cholec80 excerpts for the Cholec80-CVS check (tools/eval/clip_moment.py).

For each video: stream it out of the Cholec80 zip, keep 120 s around the first
clip-applier second (75 s before, 45 s after, same cut as fetch_cholec80.py), and
delete the full video. Videos are never ones in c80cvs_labels.NOT_HELD_OUT.

usage: python3 -I fetch_c80cvs_heldout.py 75 4 20 ...
"""
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "eval"))
from zipfetch import ZipIndex  # noqa: E402
import c80cvs_labels as labels  # noqa: E402

URL = "https://s3.unistra.fr/camma_public/datasets/cholec80/cholec80.zip"
ROOT = os.path.join(HERE, "..", "..", "data", "cholec80")


def main(videos):
    z = ZipIndex(URL, os.path.join(ROOT, "index.json"))
    for v in videos:
        if v in labels.NOT_HELD_OUT:
            print(f"video{v:02d} is not held out, skipped", flush=True)
            continue
        tag = f"video{v:02d}"
        t0 = labels.first_clip_second(v)
        start = max(0, t0 - 75)
        out = os.path.join(ROOT, f"{tag}_clip_excerpt_from_{start}s.mp4")
        if os.path.exists(out):
            print(tag, "have", flush=True)
            continue
        mp4 = os.path.join(ROOT, f"{tag}.mp4")
        if not os.path.exists(mp4):
            print(tag, "downloading", flush=True)
            z.stream_to(f"videos/{tag}.mp4", mp4)
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-ss", str(start), "-i", mp4, "-t", "120",
                        "-c:v", "libx264", "-crf", "18", "-an", out], check=True)
        os.remove(mp4)
        print(tag, "ok", out, flush=True)


if __name__ == "__main__":
    main([int(a) for a in sys.argv[1:]])
