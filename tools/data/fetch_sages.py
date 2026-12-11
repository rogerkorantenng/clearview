"""Grab only the rated frames of the SAGES CVS Challenge 2024 clips.

The release is 64 GB of 90 s clips; raters scored one frame every 5 s. ffmpeg
seeks over HTTP range requests, so each rated frame costs a GOP, not a clip.
Output: data/sages/<split>/<clip>/<frame_id>.jpg (short side 256 px) plus
frame.csv / video.csv copied from the release. Resumable.

usage: python3 -I fetch_sages.py train|test [max_clips]
"""
import os
import subprocess
import sys
import urllib.request
from concurrent.futures import ThreadPoolExecutor

from huggingface_hub import HfApi, hf_hub_download

REPO = "CAMMA-public/SAGES_CVS_Challenge_2024"
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data", "sages")


def cdn_url(path):
    url = f"https://huggingface.co/datasets/{REPO}/resolve/main/{path}"

    class NoRedirect(urllib.request.HTTPRedirectHandler):
        def redirect_request(self, *a, **k):
            return None

    opener = urllib.request.build_opener(NoRedirect)
    try:
        opener.open(urllib.request.Request(url, method="HEAD"), timeout=60)
    except urllib.error.HTTPError as e:
        if e.code in (301, 302, 303, 307, 308):
            return e.headers["Location"]
        raise
    return url


def fps_of(url):
    out = subprocess.run(
        ["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
         "stream=r_frame_rate", "-of", "csv=p=0", url],
        capture_output=True, text=True, timeout=120).stdout.strip()
    num, den = out.split("/")
    return float(num) / float(den)


def grab(url, t, dst):
    if os.path.exists(dst):
        return True
    for _ in range(3):
        r = subprocess.run(
            ["ffmpeg", "-v", "error", "-y", "-ss", f"{t:.3f}", "-i", url, "-frames:v", "1",
             "-vf", "scale=-2:256", "-q:v", "3", dst + ".tmp.jpg"],
            capture_output=True, timeout=180)
        if r.returncode == 0 and os.path.exists(dst + ".tmp.jpg"):
            os.replace(dst + ".tmp.jpg", dst)
            return True
    return False


def clip(split, cid):
    d = os.path.join(ROOT, split, cid)
    os.makedirs(d, exist_ok=True)
    if os.path.exists(os.path.join(d, "DONE")):
        return cid, "skip"
    for f in ("frame.csv", "video.csv"):
        if not os.path.exists(os.path.join(d, f)):
            p = hf_hub_download(REPO, f"{split}/labels/{cid}/{f}", repo_type="dataset")
            with open(p, "rb") as src, open(os.path.join(d, f), "wb") as dst:
                dst.write(src.read())
    ids = [int(line.split(",")[0]) for line in open(os.path.join(d, "frame.csv")).read().split("\n")[1:] if line]
    url = cdn_url(f"{split}/videos/{cid}.mp4")
    fps = fps_of(url)
    with open(os.path.join(d, "fps.txt"), "w") as f:
        f.write(f"{fps}\n")
    with ThreadPoolExecutor(9) as ex:
        ok = list(ex.map(lambda i: grab(url, i / fps, os.path.join(d, f"{i}.jpg")), ids))
    if all(ok):
        open(os.path.join(d, "DONE"), "w").close()
        return cid, "ok"
    return cid, f"partial {sum(ok)}/{len(ok)}"


def main():
    split = sys.argv[1]
    cap = int(sys.argv[2]) if len(sys.argv) > 2 else 10 ** 9
    api = HfApi()
    clips = sorted(os.path.basename(f.path)[:-4] for f in
                   api.list_repo_tree(REPO, repo_type="dataset", path_in_repo=f"{split}/videos")
                   if f.path.endswith(".mp4"))[:cap]
    os.makedirs(os.path.join(ROOT, split), exist_ok=True)
    meta = hf_hub_download(REPO, f"{split}/labels/metadata.csv", repo_type="dataset")
    with open(meta, "rb") as src, open(os.path.join(ROOT, split, "metadata.csv"), "wb") as dst:
        dst.write(src.read())
    print(split, len(clips), "clips", flush=True)
    n = 0
    with ThreadPoolExecutor(2) as ex:
        for cid, status in ex.map(lambda c: _safe(split, c), clips):
            n += 1
            print(n, cid, status, flush=True)


def _safe(split, cid):
    try:
        return clip(split, cid)
    except Exception as e:  # keep going; a re-run picks the clip up again
        return cid, f"error {e!r}"


if __name__ == "__main__":
    main()
