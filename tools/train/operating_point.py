"""Pick the gate's "seen" threshold per criterion on VALIDATION frames.

A false "seen" can let a clip through in silence, so the gate's latch uses a
stricter point than the model's balanced-accuracy threshold: the lowest
probability at which validation specificity reaches --spec (default 0.90).
Writes eval/operating_point.json; the values go into GateConfig.
"""
import argparse, json, os, sys
import numpy as np
import onnxruntime as ort
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from evaluate import run  # noqa: E402
from dataset import load_rows  # noqa: E402
from metrics import sens_spec  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("model")
ap.add_argument("--spec", type=float, default=0.90)
args = ap.parse_args()
sess = ort.InferenceSession(args.model, providers=["CPUExecutionProvider"])
rows = load_rows({"val"}, {"endoscapes", "sages"})
P, Y, M = run(sess, rows)
def point(target):
    out = {}
    for k, name in enumerate(["two_structures", "triangle", "plate"]):
        y = (Y[:, k] >= 0.5).astype(int)
        p = P[:, k]
        for t in np.linspace(0.5, 0.995, 100):
            sens, spec = sens_spec(y, (p >= t).astype(int))
            if spec >= target:
                break
        out[name] = dict(threshold=float(t), val_sensitivity=sens, val_specificity=spec, val_frames=len(y))
    return out


EV = os.path.join(os.path.dirname(__file__), "..", "..", "eval")
json.dump(point(args.spec), open(os.path.join(EV, "operating_point.json"), "w"), indent=1)
allp = {f"{t:.2f}": point(t) for t in (0.90, 0.95, 0.98)}
json.dump(allp, open(os.path.join(EV, "operating_points.json"), "w"), indent=1)
print(json.dumps({k: {n: round(v["threshold"], 3) for n, v in d.items()} for k, d in allp.items()}))
