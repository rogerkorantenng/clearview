"""Train the frame reader: MobileNetV3-Large, five sigmoid outputs.

  outputs = [two_structures, triangle, plate, clipper, scissors]

CVS heads learn from Endoscapes-CVS201 + SAGES CVS 2024 (soft rater means);
instrument heads learn from Cholec80 tool presence. Losses are masked where a
source has no label. The epoch with the best validation mean AP is kept; per
output thresholds that maximise validation balanced accuracy are folded into
the exported graph as a logit offset, so 0.5 is the decision point on target.
Test sets are not touched here (see score_heldout.py).

usage: python tools/train/train.py [--epochs 14] [--out models/clearview_reader]
"""
import argparse
import json
import math
import os
import time

import numpy as np
import torch
import torch.nn as nn
import torchvision

from dataset import MODEL_H, MODEL_W, Frames, load_rows
from metrics import average_precision, best_threshold, balanced_accuracy

NAMES = ["two_structures", "triangle", "plate", "clipper", "scissors"]


class Reader(nn.Module):
    def __init__(self, pretrained=True):
        super().__init__()
        w = torchvision.models.MobileNet_V3_Large_Weights.IMAGENET1K_V2 if pretrained else None
        net = torchvision.models.mobilenet_v3_large(weights=w)
        self.features = net.features
        self.pool = nn.AdaptiveAvgPool2d(1)
        self.head = nn.Sequential(nn.Linear(960, 512), nn.Hardswish(), nn.Dropout(0.3), nn.Linear(512, 5))
        self.register_buffer("offset", torch.zeros(5))

    def forward(self, x):
        z = self.head(torch.flatten(self.pool(self.features(x)), 1))
        return z + self.offset


class Exported(nn.Module):
    """What ships: logits + calibration offset -> probabilities."""

    def __init__(self, reader):
        super().__init__()
        self.reader = reader

    def forward(self, frames):
        return torch.sigmoid(self.reader(frames))


@torch.no_grad()
def predict(model, loader, dev):
    model.eval()
    P, Y, M = [], [], []
    for x, y, m in loader:
        with torch.autocast("cuda", dtype=torch.bfloat16):
            z = model(x.to(dev, non_blocking=True))
        P.append(torch.sigmoid(z.float()).cpu())
        Y.append(y)
        M.append(m)
    return torch.cat(P).numpy(), torch.cat(Y).numpy(), torch.cat(M).numpy()


def summarize(P, Y, M, thresholds=None):
    out = {}
    for k, name in enumerate(NAMES):
        sel = M[:, k] > 0
        if sel.sum() == 0:
            continue
        y = (Y[sel, k] >= 0.5).astype(int)
        p = P[sel, k]
        t = 0.5 if thresholds is None else thresholds[k]
        out[name] = dict(n=int(sel.sum()), positives=int(y.sum()), ap=average_precision(y, p),
                         balanced_accuracy=balanced_accuracy(y, (p >= t).astype(int)))
    return out


def seed_worker(i):
    np.random.seed((torch.initial_seed() + i) % 2 ** 32)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--epochs", type=int, default=14)
    ap.add_argument("--batch", type=int, default=64)
    ap.add_argument("--lr", type=float, default=4e-4)
    ap.add_argument("--workers", type=int, default=6)
    ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "..", "..", "models", "clearview_reader"))
    ap.add_argument("--seed", type=int, default=7)
    ap.add_argument("--smoke", action="store_true", help="tiny run on train rows only, to test the plumbing")
    args = ap.parse_args()
    torch.manual_seed(args.seed)
    np.random.seed(args.seed)
    dev = "cuda"

    train_rows = load_rows({"train"})
    val_rows = load_rows({"val"})
    if args.smoke:
        train_rows = train_rows[::10]
        val_rows = train_rows[::5]
    print("train", len(train_rows), "val", len(val_rows), flush=True)
    tl = torch.utils.data.DataLoader(Frames(train_rows, True), batch_size=args.batch, shuffle=True,
                                     num_workers=args.workers, pin_memory=True, drop_last=True,
                                     persistent_workers=True, worker_init_fn=seed_worker)
    vl = torch.utils.data.DataLoader(Frames(val_rows, False), batch_size=128, shuffle=False,
                                     num_workers=args.workers, pin_memory=True, persistent_workers=True)

    model = Reader().to(dev).to(memory_format=torch.channels_last)
    opt = torch.optim.AdamW([
        {"params": model.features.parameters(), "lr": args.lr * 0.5},
        {"params": model.head.parameters(), "lr": args.lr},
    ], weight_decay=1e-4)
    steps = args.epochs * len(tl)
    sched = torch.optim.lr_scheduler.OneCycleLR(opt, max_lr=[args.lr * 0.5, args.lr], total_steps=steps,
                                                pct_start=0.1)
    # Instruments are present in a small fraction of frames: weight their positives
    # by the negative/positive ratio in the training rows (capped), CVS heads unweighted.
    ys = np.array([[float(r[k]) for k in ("clipper", "scissors")] for r in train_rows])
    pw = [1.0, 1.0, 1.0]
    for j in range(2):
        col = ys[:, j][~np.isnan(ys[:, j])]
        pw.append(float(min(10.0, (len(col) - col.sum()) / max(1.0, col.sum()))) if len(col) else 1.0)
    print("pos_weight", [round(v, 2) for v in pw], flush=True)
    bce = nn.BCEWithLogitsLoss(reduction="none", pos_weight=torch.tensor(pw, device=dev))

    best, best_state, log = -1.0, None, []
    for ep in range(args.epochs):
        model.train()
        t0, tot, n = time.time(), 0.0, 0
        for x, y, m in tl:
            x = x.to(dev, non_blocking=True).to(memory_format=torch.channels_last)
            y, m = y.to(dev), m.to(dev)
            with torch.autocast("cuda", dtype=torch.bfloat16):
                z = model(x)
            loss_el = bce(z.float(), y) * m
            # Normalise per output so the five heads weigh the same regardless of label counts.
            loss = (loss_el.sum(0) / m.sum(0).clamp(min=1)).sum()
            opt.zero_grad(set_to_none=True)
            loss.backward()
            opt.step()
            sched.step()
            tot += loss.item()
            n += 1
        P, Y, M = predict(model, vl, dev)
        s = summarize(P, Y, M)
        score = float(np.nanmean([v["ap"] for v in s.values()]))
        score = -0.5 if np.isnan(score) else score
        log.append(dict(epoch=ep, loss=tot / n, val=s, val_mean_ap=score, secs=time.time() - t0))
        print(f"ep {ep} loss {tot / n:.4f} val mAP {score:.3f} " +
              " ".join(f"{k}:{v['ap']:.2f}" for k, v in s.items()) + f" ({time.time() - t0:.0f}s)", flush=True)
        if score > best:
            best = score
            best_state = {k: v.detach().clone() for k, v in model.state_dict().items()}

    model.load_state_dict(best_state)
    P, Y, M = predict(model, vl, dev)
    thresholds = []
    for k in range(5):
        sel = M[:, k] > 0
        thresholds.append(best_threshold((Y[sel, k] >= 0.5).astype(int), P[sel, k]) if sel.any() else 0.5)
    offset = torch.tensor([-math.log(t / (1 - t)) for t in thresholds], device=dev)
    model.offset.copy_(offset)

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    torch.save(model.state_dict(), args.out + ".pt")
    exp = Exported(model.float().eval().cpu())
    dummy = torch.zeros(1, 3, MODEL_H, MODEL_W)
    torch.onnx.export(exp, (dummy,), args.out + ".onnx", input_names=["frames"], output_names=["probs"],
                      opset_version=17, dynamo=False)
    report = dict(names=NAMES, val_thresholds_raw=thresholds, best_val_mean_ap=best, epochs=log,
                  val_after_calibration=summarize(*predict(model.to(dev), vl, dev)),
                  train_rows=len(train_rows), val_rows=len(val_rows), input=[1, 3, MODEL_H, MODEL_W])
    with open(args.out + ".train.json", "w") as f:
        json.dump(report, f, indent=1)
    print("saved", args.out + ".onnx", "thresholds", [round(t, 3) for t in thresholds])


if __name__ == "__main__":
    main()
