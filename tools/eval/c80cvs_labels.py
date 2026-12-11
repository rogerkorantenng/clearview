"""Cholec80-CVS surgeon labels (Rios et al., Sci Data 2023;10:194, figshare 22183885, CC0)
read straight from the published xlsx, plus the first clip-applier second from the
Cholec80 tool labels.

    label_at_clip(video) -> dict with the surgeons' scores at the first clip second

A criterion counts as shown when the surgeons scored it 2 (two structures,
hepatocystic triangle) or >= 1 (cystic plate); "CVS achieved" is the dataset's own
critical_view column (total score >= 5).
"""
import os
import re
import zipfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data")
XLSX = os.path.join(ROOT, "cholec80_cvs", "cholec80-CVS.xlsx")
TOOLS = os.path.join(ROOT, "cholec80", "tool_annotations")

# Videos whose frames trained or validated the clip-applier head (tools/data/fetch_cholec80.py
# TRAIN), and 66-72, which are also Endoscapes cases. Never scored.
NOT_HELD_OUT = {13, 55, 37, 50, 59, 28, 8, 33, 73, 23, 12, 21} | set(range(66, 73))


def segments():
    sheet = zipfile.ZipFile(XLSX).read("xl/worksheets/sheet1.xml").decode()
    out = {}
    for row in re.findall(r"<row[^>]*>(.*?)</row>", sheet, re.S)[1:]:
        v = [int(float(x)) for x in re.findall(r"<v>(.*?)</v>", row)]
        out.setdefault(v[0], []).append(dict(cvs=v[1], start=v[2] * 60 + v[3], end=v[4] * 60 + v[5],
                                             two=v[6], plate=v[7], triangle=v[8], total=v[9]))
    return out


def first_clip_second(video):
    with open(os.path.join(TOOLS, f"video{video:02d}-tool.txt")) as f:
        for line in f.read().strip().split("\n")[1:]:
            col = line.split("\t")
            if col[5] == "1":  # Clipper
                return int(col[0]) // 25
    return None


def label_at(segs, t):
    """The segment covering second t; failing that, the last one that ended before t."""
    cover = [s for s in segs if s["start"] <= t <= s["end"]]
    if cover:
        return max(cover, key=lambda s: s["start"])
    before = [s for s in segs if 0 < s["end"] <= t]
    return max(before, key=lambda s: s["end"]) if before else None


def label_at_clip(video, segs=None):
    segs = segs if segs is not None else segments()
    t0 = first_clip_second(video)
    s = label_at(segs.get(video, []), t0)
    if s is None:
        return None
    shown = [s["two"] >= 2, s["triangle"] >= 2, s["plate"] >= 1]  # clearview order: c1, c2, c3
    return dict(video=video, clip_s=t0, seg_start=s["start"], seg_end=s["end"], cvs=s["cvs"],
                scores=dict(two=s["two"], triangle=s["triangle"], plate=s["plate"], total=s["total"]),
                shown=shown)


if __name__ == "__main__":
    segs = segments()
    for v in range(1, 81):
        if v in NOT_HELD_OUT:
            continue
        print(label_at_clip(v, segs))
