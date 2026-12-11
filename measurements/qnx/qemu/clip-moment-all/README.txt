Clip-moment check widened from 16 to 22 held-out Cholec80-CVS operations (2026-12-11), under the rule in
PREREGISTERED.txt (committed before any of these downloads or replays).

Budget: first download started 20:44 GMT, last replay finished 21:43:35 GMT. Inside it, the first six operations in
the pre-registered size order were fetched and replayed: 74, 52, 65, 18, 25, 14. None was dropped. Not run: 76 51 45
26 41 32 5 64 6 35 19 15 29 36 43 78 77 53 30 60 16 42 62 9 57 2 44 11 38 54 63 61 31 7 80 58 3 79 (download time).
The first attempt at video 74 used a Python range fetcher that stalled; it was killed before any excerpt existed and
the video was fetched again with parallel curl range requests. The excerpt cut is the one in
tools/data/fetch_c80cvs_heldout.py (75 s before to 45 s after the first clip second, libx264 crf 18).

The 16 earlier timelines are copies of ../clip-moment-wide/video*.qnx.jsonl (their runs are in that runs.txt).
New replays: tools/eval/clip_moment.sh with CV_CLIP_OUT=measurements/qnx/qemu/clip-moment-all on the QNX 8.0 target
(own VM, 1 GB / 2 vCPU, model sha256 cf6c1a2e..., re-checked on the target before the run, same cv-replay binary).
runs.txt carries each input's decoded-RGB sha256; all six were re-checked against the excerpts after the run.
The VM was stopped by its pidfile afterwards.

Scored with the same rules:
  python3 -I tools/eval/clip_moment.py measurements/qnx/qemu/clip-moment-all > measurements/qnx/qemu/clip-moment-all/summary.json
Intervals: python3 -I tools/eval/exact_ci.py K N (exact Clopper-Pearson 95%).

Result, 22 operations:
  17 early clips: 16 warned (94%, 95% CI 71.3-99.9%), 7 within 5 s, 8 at 5-10 s, 1 at 29.4 s (video 52, after the
  screen had wrongly shown "established"); every warning named a criterion the surgeons scored missing.
  1 missed: video 14 (surgeons' total 3 of 6). The screen never showed "established" there (it stayed "watching",
  all three criteria missing), but the clip-applier head never crossed its threshold (peak 0.17), so no warning
  was raised.
  Wrongly "established" at an early clip: 4 of 17.
  5 clips after a safe view: 4 quiet (80%, CI 28.4-99.5%), 1 false warning (video 4, surgeons 5 of 6).
  The six new operations alone: 5 of 6 early clips warned (74, 52 late; 18, 25, 65 within 5 s), 1 missed (14).
