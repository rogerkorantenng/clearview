"""Golden values for tests/test_preprocess.cpp (C++ vs Python preprocessing)."""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dataset import MODEL_H, MODEL_W, preprocess  # noqa: E402

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tests", "data")


def image(w, h):
    y, x = np.mgrid[0:h, 0:w]
    planes = [((x * 7 + y * 13 + c * 50 + (x * y) % 31) % 256) for c in range(3)]
    return np.stack(planes, -1).astype(np.uint8)


def main():
    rng = np.random.default_rng(3)
    with open(os.path.join(OUT, "preprocess_golden.txt"), "w") as f:
        w, h = 854, 480  # k = 2 box step, then bilinear
        t = preprocess(image(w, h)).numpy()
        f.write(f"{w} {h}\n")
        for _ in range(120):
            c, yy, xx = rng.integers(0, 3), rng.integers(0, MODEL_H), rng.integers(0, MODEL_W)
            f.write(f"{c} {yy} {xx} {t[c, yy, xx]:.6f}\n")
        for c, yy, xx in [(0, 0, 0), (2, MODEL_H - 1, MODEL_W - 1), (1, 0, MODEL_W - 1), (1, MODEL_H - 1, 0)]:
            f.write(f"{c} {yy} {xx} {t[c, yy, xx]:.6f}\n")
    print("wrote golden")


if __name__ == "__main__":
    main()
