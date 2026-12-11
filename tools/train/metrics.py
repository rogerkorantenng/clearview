"""Metrics without sklearn: average precision, balanced accuracy, bootstrap CI."""
import numpy as np


def average_precision(y, p):
    y = np.asarray(y).astype(int)
    p = np.asarray(p, dtype=float)
    if y.sum() == 0:
        return float("nan")
    order = np.argsort(-p, kind="mergesort")
    y = y[order]
    tp = np.cumsum(y)
    prec = tp / np.arange(1, len(y) + 1)
    return float((prec * y).sum() / y.sum())


def balanced_accuracy(y, yhat):
    y = np.asarray(y).astype(int)
    yhat = np.asarray(yhat).astype(int)
    pos, neg = y == 1, y == 0
    tpr = (yhat[pos] == 1).mean() if pos.any() else float("nan")
    tnr = (yhat[neg] == 0).mean() if neg.any() else float("nan")
    return float(np.nanmean([tpr, tnr]))


def sens_spec(y, yhat):
    y = np.asarray(y).astype(int)
    yhat = np.asarray(yhat).astype(int)
    pos, neg = y == 1, y == 0
    return (float((yhat[pos] == 1).mean()) if pos.any() else float("nan"),
            float((yhat[neg] == 0).mean()) if neg.any() else float("nan"))


def best_threshold(y, p):
    grid = np.linspace(0.05, 0.95, 91)
    scores = [balanced_accuracy(y, (p >= t).astype(int)) for t in grid]
    return float(grid[int(np.nanargmax(scores))])


def bootstrap_ci(groups, y, yhat, fn, n=1000, seed=0):
    """Resample whole videos (groups), not frames: frames of one video are not independent."""
    rng = np.random.default_rng(seed)
    groups = np.asarray(groups)
    uniq = np.unique(groups)
    idx_by = {g: np.where(groups == g)[0] for g in uniq}
    vals = []
    for _ in range(n):
        pick = rng.choice(uniq, size=len(uniq), replace=True)
        idx = np.concatenate([idx_by[g] for g in pick])
        v = fn(y[idx], yhat[idx])
        if not np.isnan(v):
            vals.append(v)
    return float(np.percentile(vals, 2.5)), float(np.percentile(vals, 97.5))
