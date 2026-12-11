"""Frame -> gate decision latency from a tracelogger .kev (traceprinter text on stdin).
clearview user events (platform.h): 1 frame in (cv-scope, d0 = frame seq), 3 read done
(cv-reader), 4 gate decided (cv-gate, d0 = frame seq). Latency = event 4 minus event 1
for the same seq.   traceprinter -f x.kev | python3 -I tools/qemu/trace_report.py"""
import json, re, sys
cps = None; ev = {1: {}, 3: {}, 4: {}}
pat = re.compile(r"t:0x([0-9a-f]+) CPU:\d+ USREVENT\s+:EVENT:(\d+)\s.*?d0:0x([0-9a-f]+)")
for line in sys.stdin:
    if cps is None:
        m = re.search(r"CYCLES_PER_SEC[:=\s]*(\d+)", line)
        if m: cps = int(m.group(1))
    m = pat.search(line)
    if m:
        e = int(m.group(2))
        if e in ev: ev[e].setdefault(int(m.group(3), 16), int(m.group(1), 16))
def stats(a, b):
    d = sorted((ev[b][s] - ev[a][s]) / cps * 1e3 for s in ev[a] if s in ev[b] and ev[b][s] >= ev[a][s])
    if not d: return None
    q = lambda p: round(d[min(len(d) - 1, int(p * len(d)))], 2)
    return {"n": len(d), "p50_ms": q(.5), "p90_ms": q(.9), "p99_ms": q(.99), "max_ms": round(d[-1], 2)}
print(json.dumps({"cycles_per_sec": cps, "frame_to_gate": stats(1, 4), "frame_to_read_done": stats(1, 3),
                  "read_done_to_gate": stats(3, 4)}, indent=1))
