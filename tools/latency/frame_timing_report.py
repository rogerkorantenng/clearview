"""Frame-to-decision and frame-to-voice latency from a pipeline trace.

Input: the host trace CSV ($CLEARVIEW_TRACE: t_ns,pid,point,a,b). The QNX
build writes the same points as tracelogger user events; a traceprinter
parser goes here once a real .kev exists (TODO, needs a target run).

usage: python3 tools/latency/frame_timing_report.py trace.csv [--out eval/latency_host.json]
"""
import argparse
import json
from collections import defaultdict

import numpy as np

FRAME_IN, READ_START, READ_DONE, GATE_DECIDE, GATE_SAY, TIMEOUT, VOICE = 1, 2, 3, 4, 5, 6, 7


def pct(v):
    v = np.asarray(v, dtype=float)
    if not len(v):
        return None
    return dict(n=int(len(v)), p50_ms=float(np.percentile(v, 50)), p99_ms=float(np.percentile(v, 99)),
                max_ms=float(v.max()))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("trace")
    ap.add_argument("--out")
    ap.add_argument("--before-ns", type=int, default=0,
                    help="only events before this CLOCK_MONOTONIC time (e.g. the first injected fault)")
    args = ap.parse_args()
    t = defaultdict(dict)  # frame -> point -> t_ns
    say_lat, voice_lat, timeouts = [], [], 0
    for line in open(args.trace):
        f = line.strip().split(",")
        if len(f) < 5:
            continue
        ts, point, a = int(f[0]), int(f[2]), f[3]
        if args.before_ns and ts >= args.before_ns:
            continue
        if point == 100 + GATE_SAY:
            say_lat.append(int(f[4][1:]) / 1e6)
        elif point == 100 + VOICE:
            voice_lat.append(int(f[4][1:]) / 1e6)
        elif point == TIMEOUT:
            timeouts += 1
        elif point in (FRAME_IN, READ_START, READ_DONE, GATE_DECIDE):
            t[int(a)].setdefault(point, ts)
    cap_to_read, read, cap_to_gate = [], [], []
    frames = len([k for k, v in t.items() if FRAME_IN in v])
    for v in t.values():
        if FRAME_IN in v and READ_START in v:
            cap_to_read.append((v[READ_START] - v[FRAME_IN]) / 1e6)
        if READ_START in v and READ_DONE in v:
            read.append((v[READ_DONE] - v[READ_START]) / 1e6)
        if FRAME_IN in v and GATE_DECIDE in v:
            cap_to_gate.append((v[GATE_DECIDE] - v[FRAME_IN]) / 1e6)
    rep = dict(frames=frames, frames_decided=len(cap_to_gate), gate_timeouts=timeouts,
               capture_to_reader_pickup=pct(cap_to_read), inference=pct(read),
               capture_to_gate_decision=pct(cap_to_gate), capture_to_spoken_decision=pct(say_lat),
               capture_to_voice_start=pct(voice_lat))
    print(json.dumps(rep, indent=1))
    if args.out:
        json.dump(rep, open(args.out, "w"), indent=1)


if __name__ == "__main__":
    main()
