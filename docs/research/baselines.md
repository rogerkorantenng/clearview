# Published CVS baselines (what our numbers are compared against)

## Endoscapes-CVS201 test set (same split we test on)
Source: Murali et al., "The Endoscapes Dataset for Surgical Scene Segmentation, Object Detection, and
Critical View of Safety Assessment", technical report, arXiv:2312.12429 (v3), Table 7. Fetched
2026-11-05 from https://arxiv.org/html/2312.12429v3. Percentages. C1 two structures, C2 hepatocystic
triangle, C3 cystic plate (dataset numbering).

| Training labels | Model | mAP C1 | C2 | C3 | avg | bAcc C1 | C2 | C3 | avg |
|---|---|---|---|---|---|---|---|---|---|
| CVS labels only | ResNet50 | 42.9 | 46.5 | 65.1 | 51.5 | 57.6 | 63.7 | 70.2 | 63.8 |
| CVS labels only | ResNet50 + reconstruction | 46.2 | 48.1 | 62.8 | 52.1 | 67.3 | 64.3 | 60.7 | 64.1 |
| CVS labels only | ResNet50-MoCov2 | 46.4 | 56.5 | 69.4 | 57.4 | 63.5 | 68.1 | 68.4 | 66.7 |
| + bounding boxes | DeepCVS | 53.7 | 44.9 | 52.9 | 50.5 | 68.7 | 69.3 | 63.4 | 67.1 |
| + bounding boxes | LG-CVS | 65.7 | 56.3 | 67.9 | 63.3 | 75.8 | 76.1 | 72.9 | 74.9 |
| + bounding boxes | SV2LSTG (video) | 65.9 | 59.0 | 70.9 | 65.3 | 70.4 | 68.4 | 73.6 | 70.8 |
| + segmentation (Seg50) | DeepCVS | 62.3 | 45.7 | 59.9 | 56.0 | 71.8 | 71.6 | 70.3 | 71.2 |

Our model is trained with CVS labels only (no boxes, no masks), so the fair rows are the first three.

## DeepCVS original paper
Mascagni et al., Ann Surg 2022;275(5):955-961, PMID 33201104: 2,854 images from 201 videos, 5-fold
cross-validation, mean average precision 71.9% and balanced accuracy 71.4% for CVS criteria. Different
protocol (cross-validation on an earlier annotation of the same 201 videos), so not directly comparable
to a fixed test split.

## SAGES CVS Challenge 2024
Alapatt, Eckhoff et al., arXiv:2509.17100: 1,000 clips from 54 institutions in 24 countries, 13 teams.
The abstract reports relative gains only ("up to a 17% relative gain"); we have not extracted the
leaderboard table, so we report our SAGES test numbers without a direct comparison.
