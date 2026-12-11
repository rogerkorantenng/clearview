"""Pull only the CVS-labelled Endoscapes-CVS201 frames (11,090 of 58,813).

Frames land in data/endoscapes/<split>/<video>_<frame>.jpg next to the
official annotation_ds_coco.json. Re-running skips files already present.
"""
import json
import os
import sys
from concurrent.futures import ThreadPoolExecutor

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from zipfetch import ZipIndex  # noqa: E402

URL = "https://s3.unistra.fr/camma_public/datasets/endoscapes/endoscapes.zip"
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data", "endoscapes")


def main():
    z = ZipIndex(URL, os.path.join(ROOT, "index.json"))
    jobs = []
    for split in ("train", "val", "test"):
        ann = json.load(open(os.path.join(ROOT, split, "annotation_ds_coco.json")))
        for im in ann["images"]:
            dst = os.path.join(ROOT, split, im["file_name"])
            if not os.path.exists(dst):
                jobs.append((f"endoscapes/{split}/{im['file_name']}", dst))
    print("to fetch", len(jobs), flush=True)

    def one(job):
        name, dst = job
        data = z.get(name)
        with open(dst + ".tmp", "wb") as f:
            f.write(data)
        os.replace(dst + ".tmp", dst)

    done = 0
    with ThreadPoolExecutor(8) as ex:
        for _ in ex.map(one, jobs):
            done += 1
            if done % 250 == 0:
                print(done, flush=True)
    print("done", done)


if __name__ == "__main__":
    main()
