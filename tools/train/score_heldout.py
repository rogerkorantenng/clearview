"""Score the shipped ONNX graph on held-out test sets. Nothing here was used
to train or to choose thresholds.

  Endoscapes-CVS201 test (40 videos)   per-criterion balanced accuracy + AP
  SAGES CVS 2024 test (300 clips)      same; different hospitals, devices, countries
  Cholec80 held-out (videos 39,46,56)  clip applier / scissors: AP, balanced accuracy,
                                       and how many seconds after the instrument first
                                       appears the model first says so
Labels: a criterion counts as met when at least 2 of 3 raters said so (mean >= 0.5).
CIs: 95% bootstrap over videos (frames of one video are not independent).

usage: python tools/train/score_heldout.py models/clearview_reader.onnx [--out eval/results.json]
"""
import argparse
import json
import os
import sys
import time

import numpy as np
import onnxruntime as ort
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dataset import ROOT, load_rows, preprocess, targets  # noqa: E402
from metrics import average_precision, balanced_accuracy, bootstrap_ci, sens_spec  # noqa: E402

NAMES = ["two_structures", "triangle", "plate", "clipper", "scissors"]


def run(sess, rows, batch=32):
    inp = sess.get_inputs()[0].name
    P, Y, M = [], [], []
    for i in range(0, len(rows), batch):
        chunk = rows[i:i + batch]
        x = np.stack([preprocess(np.asarray(Image.open(os.path.join(ROOT, r["path"])).convert("RGB"))).numpy()
                      for r in chunk])
        outs = []
        for j in range(len(chunk)):  # the graph is fixed at batch 1, as on target
            outs.append(sess.run(None, {inp: x[j:j + 1]})[0][0])
        P.append(np.stack(outs))
        for r in chunk:
            y, m = targets(r)
            Y.append(y.numpy())
            M.append(m.numpy())
    return np.concatenate(P), np.stack(Y), np.stack(M)


def score(P, Y, M, videos, k):
    sel = M[:, k] > 0
    y = (Y[sel, k] >= 0.5).astype(int)
    p = P[sel, k]
    yhat = (p >= 0.5).astype(int)
    g = np.asarray(videos)[sel]
    sens, spec = sens_spec(y, yhat)
    lo, hi = bootstrap_ci(g, y, yhat, balanced_accuracy)
    return dict(frames=int(sel.sum()), videos=int(len(np.unique(g))), positives=int(y.sum()),
                balanced_accuracy=balanced_accuracy(y, yhat), bacc_ci95=[lo, hi],
                sensitivity=sens, specificity=spec, average_precision=average_precision(y, p),
                always_no_bacc=0.5)


def onset_delay(rows, P, k):
    """Per instrument episode in held-out Cholec80: seconds from the first labelled
    frame to the first frame the model calls (p >= 0.5), within the episode."""
    by_video = {}
    for r, p in zip(rows, P[:, k]):
        sec = int(os.path.basename(r["path"]).split(".")[0])
        by_video.setdefault(r["video"], []).append((sec, int(float(r["clipper" if k == 3 else "scissors"])), p))
    delays, missed = [], 0
    for v, seq in by_video.items():
        seq.sort()
        i = 0
        while i < len(seq):
            if seq[i][1] == 1:
                j = i
                while j < len(seq) and seq[j][1] == 1:
                    j += 1
                hit = next((s for s, _, p in seq[i:j] if p >= 0.5), None)
                if hit is None:
                    missed += 1
                else:
                    delays.append(hit - seq[i][0])
                i = j
            else:
                i += 1
    d = np.asarray(delays, dtype=float)
    return dict(episodes=len(delays) + missed, detected=len(delays), missed=missed,
                median_delay_s=float(np.median(d)) if len(d) else None,
                p90_delay_s=float(np.percentile(d, 90)) if len(d) else None)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("model")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "..", "..", "eval", "results.json"))
    ap.add_argument("--threads", type=int, default=8)
    args = ap.parse_args()
    so = ort.SessionOptions()
    so.intra_op_num_threads = args.threads
    sess = ort.InferenceSession(args.model, so, providers=["CPUExecutionProvider"])
    report = dict(model=os.path.basename(args.model), ort=ort.__version__, when=time.strftime("%Y-%m-%d %H:%M"))

    for source in ("endoscapes", "sages"):
        rows = load_rows({"test"}, {source})
        if not rows:
            continue
        P, Y, M = run(sess, rows)
        vids = [r["video"] for r in rows]
        report[source] = {NAMES[k]: score(P, Y, M, vids, k) for k in range(3)}
        report[source]["mean_balanced_accuracy"] = float(np.mean([report[source][NAMES[k]]["balanced_accuracy"]
                                                                  for k in range(3)]))
        report[source]["mean_average_precision"] = float(np.mean([report[source][NAMES[k]]["average_precision"]
                                                                  for k in range(3)]))
        # Tool head on CVS footage: Endoscapes ends before the first clip, so most of these
        # frames have no clip applier. Firing here is an upper bound on false alarms.
        report[source]["tool_head_fires_on_cvs_frames"] = dict(
            clipper=float((P[:, 3] >= 0.5).mean()), scissors=float((P[:, 4] >= 0.5).mean()))
        print(source, json.dumps(report[source], indent=1), flush=True)

    rows = load_rows({"test"}, {"cholec80"})
    if rows:
        P, Y, M = run(sess, rows)
        vids = [r["video"] for r in rows]
        report["cholec80"] = {NAMES[k]: score(P, Y, M, vids, k) for k in (3, 4)}
        report["cholec80"]["clipper_onset"] = onset_delay(rows, P, 3)
        report["cholec80"]["scissors_onset"] = onset_delay(rows, P, 4)
        print("cholec80", json.dumps(report["cholec80"], indent=1), flush=True)

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w") as f:
        json.dump(report, f, indent=1)
    print("wrote", args.out)


if __name__ == "__main__":
    main()
