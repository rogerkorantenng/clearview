"""Images and preprocessing shared by training, evaluation and the parity test.

`preprocess` is the Python twin of clearview::preprocess_rgb in
src/core/cvs_model.cpp: integer box average when the source is at least
twice the target, then bilinear with half-pixel centres, ImageNet norm.
"""
import csv
import math
import os

import numpy as np
import torch
import torch.nn.functional as F
from PIL import Image, ImageFilter

MODEL_W, MODEL_H = 320, 192
MEAN = torch.tensor([0.485, 0.456, 0.406]).view(3, 1, 1)
STD = torch.tensor([0.229, 0.224, 0.225]).view(3, 1, 1)
ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "data")


def preprocess(rgb_u8: np.ndarray) -> torch.Tensor:
    """HxWx3 uint8 -> 3xHxW float, exactly as the C++ reader does it."""
    h, w = rgb_u8.shape[:2]
    x = torch.from_numpy(np.ascontiguousarray(rgb_u8)).permute(2, 0, 1).float().unsqueeze(0) / 255.0
    k = max(1, min(w // MODEL_W, h // MODEL_H))
    if k > 1:
        x = F.avg_pool2d(x, kernel_size=k, stride=k)
    x = F.interpolate(x, size=(MODEL_H, MODEL_W), mode="bilinear", align_corners=False, antialias=False)
    return ((x[0] - MEAN) / STD).contiguous()


def load_rows(splits, sources=None):
    rows = []
    with open(os.path.join(ROOT, "index.csv")) as f:
        for r in csv.DictReader(f):
            if r["split"] in splits and (sources is None or r["source"] in sources):
                rows.append(r)
    return rows


def targets(r):
    vals = [float(r[k]) for k in ("c1", "c2", "c3", "clipper", "scissors")]
    y = torch.tensor([0.0 if math.isnan(v) else v for v in vals])
    m = torch.tensor([0.0 if math.isnan(v) else 1.0 for v in vals])
    return y, m


class Frames(torch.utils.data.Dataset):
    def __init__(self, rows, train):
        self.rows = rows
        self.train = train

    def __len__(self):
        return len(self.rows)

    def __getitem__(self, i):
        r = self.rows[i]
        im = Image.open(os.path.join(ROOT, r["path"])).convert("RGB")
        if self.train:
            im = augment(im)
        x = preprocess(np.asarray(im))
        y, m = targets(r)
        return x, y, m


def augment(im):
    rng = np.random
    w, h = im.size
    # Mild zoom/shift: the scope moves, the anatomy stays the same.
    s = rng.uniform(0.82, 1.0)
    cw, ch = int(w * s), int(h * s)
    x0, y0 = rng.randint(0, w - cw + 1), rng.randint(0, h - ch + 1)
    im = im.crop((x0, y0, x0 + cw, y0 + ch))
    if rng.rand() < 0.3:
        im = im.rotate(rng.uniform(-10, 10), resample=Image.BILINEAR)
    if rng.rand() < 0.25:
        im = im.filter(ImageFilter.GaussianBlur(radius=rng.uniform(0.3, 1.5)))
    a = np.asarray(im).astype(np.float32)
    # Brightness / contrast / colour cast differ between towers and hospitals.
    a = a * rng.uniform(0.75, 1.25) + rng.uniform(-20, 20)
    a = (a - a.mean()) * rng.uniform(0.8, 1.2) + a.mean()
    a = a * rng.uniform(0.92, 1.08, size=(1, 1, 3))
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))
