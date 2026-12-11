"""Gate-level evaluation: replay whole SAGES clips and compare what the gate
says, moment by moment, with the raters' frame labels (every 5 s, a criterion
is met when 2 of 3 raters say so; each label holds for the 5 s around it).

  false "established"  seconds the gate says all three are seen while the
                       raters do not have all three (the dangerous error)
  true "established"   seconds both agree all three are met
  per criterion        seconds the gate holds "seen" while the raters say not met

  readings --split val|test   run cv-replay (model + gate) once per clip, cache the readings
  tune                        grid over gate timing on VALIDATION clips only, pick a config
  report --split test         score one config (default: the tuned one) once

Writes eval/gate_vs_raters_<split>.json and eval/gate_tuning.json.
"""
import argparse
import csv
import glob
import itertools
import json
import os
import subprocess

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
CLIPS = os.path.join(ROOT, "data", "sages_clips")
CACHE = os.path.join(ROOT, "data", "replays")
REPLAY = os.path.join(ROOT, "build", "cv-replay")
NAMES = ["two_structures", "triangle", "plate"]


def clips(split):
    return sorted(glob.glob(os.path.join(CLIPS, split, "*.mp4")))


def fps_of(mp4):
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=r_frame_rate",
                          "-of", "csv=p=0", mp4], capture_output=True, text=True).stdout.strip()
    n, d = out.split("/")
    return float(n) / float(d)


def labels(mp4):
    fps_guess = fps_of(mp4)
    rows = list(csv.DictReader(open(mp4[:-4] + ".frame.csv")))
    out = []
    for r in rows:
        met = [sum(int(r[f"c{k}_rater{j}"]) for j in (1, 2, 3)) >= 2 for k in (1, 2, 3)]
        out.append((int(r["frame_id"]) / fps_guess, met))
    return out


def readings(split):
    os.makedirs(os.path.join(CACHE, split), exist_ok=True)
    for mp4 in clips(split):
        dst = os.path.join(CACHE, split, os.path.basename(mp4)[:-4] + ".jsonl")
        if os.path.exists(dst):
            continue
        with open(dst + ".tmp", "w") as f:
            subprocess.run([REPLAY, "--video", mp4], stdout=f, check=True, cwd=ROOT)
        os.replace(dst + ".tmp", dst)
        print("replayed", os.path.basename(mp4), flush=True)


def gate_run(jsonl, cfg):
    args = [REPLAY, "--readings", jsonl]
    for k, v in cfg.items():
        args += [f"--{k}", v if isinstance(v, str) else str(v)]
    out = subprocess.run(args, capture_output=True, text=True, check=True, cwd=ROOT).stdout
    return [json.loads(l) for l in out.splitlines()]


def score_clip(mp4, rows):
    lab = labels(mp4)
    res = dict(false_est_s=0.0, true_est_s=0.0, all3_s=0.0, not_all3_s=0.0, clear_s=0.0,
               false_seen_s=[0.0, 0.0, 0.0], first_false_est=None)
    prev_t = None
    for x in rows:
        t = x["t"]
        dt = 0.1 if prev_t is None else min(0.5, t - prev_t)
        prev_t = t
        met = min(lab, key=lambda l: abs(l[0] - t))[1]
        all3 = all(met)
        clear = x["mode"] == "clear"
        res["all3_s" if all3 else "not_all3_s"] += dt
        if clear:
            res["clear_s"] += dt
            if all3:
                res["true_est_s"] += dt
            else:
                res["false_est_s"] += dt
                if res["first_false_est"] is None:
                    res["first_false_est"] = round(t, 1)
        for k in range(3):
            if x["crit"][k] == 2 and not met[k]:
                res["false_seen_s"][k] += dt
    return res


def summarize(split, cfg):
    per, tot = {}, dict(false_est_s=0, true_est_s=0, all3_s=0, not_all3_s=0, false_seen_s=[0, 0, 0])
    for mp4 in clips(split):
        jl = os.path.join(CACHE, split, os.path.basename(mp4)[:-4] + ".jsonl")
        r = score_clip(mp4, gate_run(jl, cfg))
        per[os.path.basename(mp4)[:8]] = {k: (round(v, 1) if isinstance(v, float) else
                                              ([round(a, 1) for a in v] if isinstance(v, list) else v))
                                          for k, v in r.items()}
        for k in ("false_est_s", "true_est_s", "all3_s", "not_all3_s"):
            tot[k] += r[k]
        tot["false_seen_s"] = [a + b for a, b in zip(tot["false_seen_s"], r["false_seen_s"])]
    tot["false_est_rate"] = tot["false_est_s"] / max(1e-9, tot["not_all3_s"])  # share of not-established time called established
    tot["true_est_recall"] = tot["true_est_s"] / max(1e-9, tot["all3_s"])
    tot["clips"] = len(per)
    tot["clips_with_false_est"] = sum(1 for v in per.values() if v["false_est_s"] > 0)
    return tot, per


GRID = dict(
    spec=["0.90", "0.95", "0.98"],
    **{"confirm-s": [1.5, 3.0, 5.0], "refresh-s": [5.0, 10.0, 20.0], "revoke-s": [2.0, 3.0]},
)


def thresholds(spec):
    op = json.load(open(os.path.join(ROOT, "eval", "operating_points.json")))[spec]
    hi = ",".join(f"{op[n]['threshold']:.3f}" for n in NAMES)
    lo = ",".join(f"{max(0.05, op[n]['threshold'] - 0.25):.3f}" for n in NAMES)
    return hi, lo


def tune(max_false_rate):
    best, log = None, []
    keys = list(GRID)
    for combo in itertools.product(*[GRID[k] for k in keys]):
        c = dict(zip(keys, combo))
        hi, lo = thresholds(c.pop("spec"))
        cfg = dict(c, hi=hi, lo=lo)
        tot, _ = summarize("val", cfg)
        entry = dict(spec=combo[0], **cfg, false_est_rate=tot["false_est_rate"], true_est_recall=tot["true_est_recall"])
        log.append(entry)
        ok = tot["false_est_rate"] <= max_false_rate
        key = (ok, tot["true_est_recall"] if ok else -tot["false_est_rate"])
        if best is None or key > best[0]:
            best = (key, entry)
        print(json.dumps(entry), flush=True)
    out = dict(rule=f"highest true-established recall with false-established rate <= {max_false_rate} on validation clips",
               chosen=best[1], grid=log)
    json.dump(out, open(os.path.join(ROOT, "eval", "gate_tuning.json"), "w"), indent=1)
    print("chosen", json.dumps(best[1]))


def report(split, cfg_name):
    if cfg_name == "tuned":
        ch = json.load(open(os.path.join(ROOT, "eval", "gate_tuning.json")))["chosen"]
        cfg = {k: ch[k] for k in ("confirm-s", "refresh-s", "revoke-s", "hi", "lo")}
    else:
        cfg = {}
    tot, per = summarize(split, cfg)
    out = dict(split=split, config=cfg or "built-in defaults", total=tot, clips=per)
    json.dump(out, open(os.path.join(ROOT, "eval", f"gate_vs_raters_{split}.json"), "w"), indent=1)
    print(json.dumps(out, indent=1))


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["readings", "tune", "report"])
    ap.add_argument("--split", default="val")
    ap.add_argument("--max-false-rate", type=float, default=0.05)
    ap.add_argument("--config", default="tuned", choices=["tuned", "defaults"])
    a = ap.parse_args()
    if a.cmd == "readings":
        readings(a.split)
    elif a.cmd == "tune":
        tune(a.max_false_rate)
    else:
        report(a.split, a.config)
