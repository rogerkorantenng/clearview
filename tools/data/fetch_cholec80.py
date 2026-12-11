"""Cholec80 instrument labels for the clip/cut-intent head.

For each chosen video: inflate it out of the 75 GB zip by range requests,
write the 1 fps frames that carry tool labels (short side 256 px), and for
held-out videos also keep a full-rate excerpt around the first clip for the
replay demo. The source mp4 is deleted after each video.

usage: python3 -I fetch_cholec80.py
"""
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from zipfetch import ZipIndex  # noqa: E402

URL = "https://s3.unistra.fr/camma_public/datasets/cholec80/cholec80.zip"
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data", "cholec80")

# Small videos, none of the six that are also Endoscapes cases (66-72).
TRAIN = [13, 55, 37, 50, 59, 28, 8, 33, 73, 23, 12, 21]
HELD_OUT = [39, 46, 56]


def first_clip_second(tool_txt):
    rows = [r.split("\t") for r in tool_txt.strip().split("\n")[1:]]
    for r in rows:
        if r[5] == "1":  # Clipper column
            return int(r[0]) // 25
    return None


def main():
    z = ZipIndex(URL, os.path.join(ROOT, "index.json"))
    for sub in ("tool_annotations", "phase_annotations"):
        os.makedirs(os.path.join(ROOT, sub), exist_ok=True)
    # Held-out videos early, so the instrument head can be scored as soon as possible.
    for v in TRAIN[:6] + HELD_OUT + TRAIN[6:]:
        tag = f"video{v:02d}"
        out = os.path.join(ROOT, "frames", tag)
        if os.path.exists(os.path.join(out, "DONE")):
            print(tag, "skip", flush=True)
            continue
        tool = z.get(f"tool_annotations/{tag}-tool.txt").decode()
        open(os.path.join(ROOT, "tool_annotations", f"{tag}-tool.txt"), "w").write(tool)
        phase = z.get(f"phase_annotations/{tag}-phase.txt").decode()
        open(os.path.join(ROOT, "phase_annotations", f"{tag}-phase.txt"), "w").write(phase)
        mp4 = os.path.join(ROOT, f"{tag}.mp4")
        if not os.path.exists(mp4):
            print(tag, "downloading", flush=True)
            z.stream_to(f"videos/{tag}.mp4", mp4)
        os.makedirs(out, exist_ok=True)
        # Frame index k*25 at 25 fps is t = k seconds; fps=1 picks those frames.
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", mp4, "-vf", "fps=1,scale=-2:256",
                        "-q:v", "3", "-start_number", "0", os.path.join(out, "%05d.jpg")], check=True)
        if v in HELD_OUT:
            t0 = first_clip_second(tool)
            if t0 is not None:
                start = max(0, t0 - 75)
                subprocess.run(["ffmpeg", "-v", "error", "-y", "-ss", str(start), "-i", mp4, "-t", "120",
                                "-c:v", "libx264", "-crf", "18", "-an",
                                os.path.join(ROOT, f"{tag}_clip_excerpt_from_{start}s.mp4")], check=True)
        open(os.path.join(out, "DONE"), "w").close()
        os.remove(mp4)
        print(tag, "ok", flush=True)


if __name__ == "__main__":
    main()
