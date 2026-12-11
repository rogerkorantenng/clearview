"""Outage re-latch check on real readings (model outputs from a held-out SAGES clip).
  outage_relatch.py make <readings.jsonl> <t_start> <out_dir>   -> frozen.jsonl, stall.jsonl
  outage_relatch.py score <gate output.jsonl> <t_start> <t_end>
frozen: readings from t_start for 3 s carry the frozen-picture flag (what the reader's
FreezeDetector sets). stall: readings in [t_start, t_start+0.45) are dropped (a camera
stall shorter than gap_reset_s). Score: seconds from the end of the outage to the first
"established" (mode=clear) after it.
"""
import json
import os
import sys

FROZEN = 1 << 4
if sys.argv[1] == "make":
    src, t0, out = sys.argv[2], float(sys.argv[3]), sys.argv[4]
    rows = [json.loads(l) for l in open(src)]
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, "frozen.jsonl"), "w") as f:
        for r in rows:
            if t0 <= r["t"] < t0 + 3.0:
                r = dict(r, q=dict(r["q"], flags=r["q"]["flags"] | FROZEN))
            f.write(json.dumps(r, separators=(",", ":")) + "\n")
    with open(os.path.join(out, "stall.jsonl"), "w") as f:
        for r in rows:
            if not (t0 <= r["t"] < t0 + 0.45):
                f.write(json.dumps(r, separators=(",", ":")) + "\n")
else:
    rows = [json.loads(l) for l in open(sys.argv[2]) if l.startswith("{")]
    t0, t1 = float(sys.argv[3]), float(sys.argv[4])
    during = [r["mode"] for r in rows if t0 <= r["t"] < t1]
    after = [r["t"] for r in rows if r["t"] >= t1 and r["mode"] == "clear"]
    print(json.dumps(dict(clear_during=during.count("clear"), first_clear_after_s=round(after[0] - t1, 2) if after else None)))
