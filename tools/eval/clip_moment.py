"""Did clearview warn at the real clip moment? Scored against the Cholec80-CVS surgeons.

Input: the QNX cv-replay timelines from tools/eval/clip_moment.sh (one per held-out
excerpt) and the surgeons' labels (c80cvs_labels.py). The clip moment t0 is the first
second the Cholec80 tool labels show the clip applier; each excerpt starts 75 s before it.

Per video:
  label     the surgeons' CVS scores for the segment covering t0 (or the last one before)
  at_t0     what the gate said at t0: established ("clear") or not, and which criteria it lacked
  warn      first warning that starts in [t0 - 5 s, t0 + 30 s], and its offset from t0
  outcome   CVS not achieved:  "warned" (warning within 5 s of t0), "late" (5-30 s), "missed"
            CVS achieved:      "quiet" (no warning within 5 s of t0), "false warning"
  named     for a warning: did it name a criterion the surgeons scored as not shown?

usage: python3 -I tools/eval/clip_moment.py measurements/qnx/qemu/clip-moment > measurements/qnx/qemu/clip-moment/summary.json
"""
import glob
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import c80cvs_labels as labels  # noqa: E402

LEAD_S = 75.0       # excerpt start = t0 - 75 s (tools/data/fetch_c80cvs_heldout.py)
ON_TIME_S = 5.0
LATE_S = 30.0
NAMES = ("two structures", "hepatocystic triangle", "cystic plate")


def timeline(path):
    with open(path) as f:
        return [json.loads(line) for line in f if line.strip()]


def missing_names(mask):
    return [NAMES[c] for c in range(3) if mask & (1 << c)]


def score(video, rows, segs):
    lab = labels.label_at_clip(video, segs)
    t0 = LEAD_S
    at = min(rows, key=lambda r: abs(r["t"] - t0))
    warn = None
    prev = None
    for r in rows:
        if r["mode"] == "warn" and (prev is None or prev["mode"] != "warn") and t0 - ON_TIME_S <= r["t"] <= t0 + LATE_S:
            warn = r
            break
        prev = r
    offset = None if warn is None else round(warn["t"] - t0, 2)
    if lab["cvs"]:
        outcome = "false warning" if warn is not None and offset <= ON_TIME_S else "quiet"
    elif warn is None:
        outcome = "missed"
    else:
        outcome = "warned" if offset <= ON_TIME_S else "late"
    not_shown = [NAMES[c] for c in range(3) if not lab["shown"][c]]
    named = None
    if warn is not None:
        named = sorted(set(missing_names(warn["missing"])) & set(not_shown))
    return dict(video=video, clip_s=lab["clip_s"], label_segment_s=[lab["seg_start"], lab["seg_end"]],
                surgeons=dict(cvs_achieved=bool(lab["cvs"]), **lab["scores"], not_shown=not_shown),
                at_t0=dict(mode=at["mode"], missing=missing_names(at["missing"]), blind=at["blind"]),
                warning=None if warn is None else dict(offset_s=offset, missing=missing_names(warn["missing"]),
                                                      names_a_criterion_surgeons_left_out=named),
                outcome=outcome)


def main(d):
    segs = labels.segments()
    per = []
    for p in sorted(glob.glob(os.path.join(d, "video*.qnx.jsonl"))):
        v = int(os.path.basename(p)[5:7])
        if v in labels.NOT_HELD_OUT:
            continue
        per.append(score(v, timeline(p), segs))
    no_cvs = [x for x in per if not x["surgeons"]["cvs_achieved"]]
    cvs = [x for x in per if x["surgeons"]["cvs_achieved"]]
    count = lambda xs, o: sum(1 for x in xs if x["outcome"] == o)
    offsets = [x["warning"]["offset_s"] for x in no_cvs if x["warning"] is not None]
    # Base rate over every held-out video with labels, whether or not its footage was fetched.
    base = [labels.label_at_clip(v, segs) for v in range(1, 81) if v not in labels.NOT_HELD_OUT]
    base = [b for b in base if b is not None]
    out = dict(
        source="Cholec80-CVS (Rios et al. 2023, figshare 22183885, CC0) + Cholec80 tool labels; "
               "gate timelines from cv-replay on the QNX target",
        rules=dict(on_time_s=ON_TIME_S, late_s=LATE_S, clip_moment="first Cholec80 clip-applier second",
                   cvs_achieved="surgeons' critical_view column (total score >= 5)"),
        held_out_with_labels=dict(videos=len(base), first_clip_without_cvs=sum(1 for b in base if not b["cvs"])),
        scored=dict(videos=len(per), clip_without_cvs=len(no_cvs), clip_with_cvs=len(cvs),
                    warned_on_time=count(no_cvs, "warned"), warned_late=count(no_cvs, "late"),
                    missed=count(no_cvs, "missed"), quiet_when_cvs=count(cvs, "quiet"),
                    false_warnings=count(cvs, "false warning"),
                    said_established_at_clip_without_cvs=sum(1 for x in no_cvs if x["at_t0"]["mode"] == "clear"),
                    warning_offsets_s=offsets),
        videos=per,
    )
    json.dump(out, sys.stdout, indent=1)
    print()


if __name__ == "__main__":
    main(sys.argv[1])
