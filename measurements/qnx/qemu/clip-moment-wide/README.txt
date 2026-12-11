Clip-moment check widened from 4 to 16 held-out Cholec80-CVS operations (2026-12-11).
Videos: the original four (39, 46, 56, 75; their timelines copied from ../clip-moment/) plus the twelve held-out
operations with the smallest download in the Cholec80 zip (4, 10, 17, 20, 22, 24, 27, 34, 40, 47, 48, 49), chosen by
size only, before any result was seen. None is in c80cvs_labels.NOT_HELD_OUT.
Each excerpt (tools/data/fetch_c80cvs_heldout.py) went through cv-replay on the QNX 8.0 target (own VM, 1 GB / 2 vCPU,
same model sha256 cf6c1a2e... and cv-replay binary as ../clip-moment/) via tools/eval/clip_moment.sh; runs.txt carries
each input's decoded-RGB sha256, re-checked against the finished excerpt after the run. A rerun of video 39 on this VM
gave the same decisions and probabilities line for line (only infer_us differs).
Scored with tools/eval/clip_moment.py (same rules: on time <= 5 s, late <= 30 s; at a clip the surgeons scored as
achieved, a warning within 5 s is false):
  python3 -I tools/eval/clip_moment.py measurements/qnx/qemu/clip-moment-wide > measurements/qnx/qemu/clip-moment-wide/summary.json
Result: 11 early clips, 11 warned (4 on time, 7 late, all within 10 s), 0 missed, each naming a criterion the surgeons
scored missing; 5 clips with the view achieved, 4 quiet, 1 false warning (video 4, surgeons' total 5 of 6).
