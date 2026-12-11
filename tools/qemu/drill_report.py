"""Score a target fault drill (tools/qemu/target/drill.sh output).

For each injected fault: what the gate showed when it hit, how long until the
pipeline showed it could not assess (gate mode "blind", or the monitor's
"offline" rule for a hung/dead gate), whether "established" (mode clear) was
ever shown after that while the fault lasted, and how long until it was back.
    python3 -I tools/qemu/drill_report.py measurements/qnx/qemu/drill-unit2 > summary.json
"""
import json, os, sys

d = sys.argv[1]
S = []
for line in open(os.path.join(d, "state.jsonl")):
    try:
        S.append(json.loads(line))
    except ValueError:
        pass
E = []
for line in open(os.path.join(d, "events.txt")):
    t, rest = line.split(" ", 1)
    E.append((int(t), rest.strip()))

def unsafe(s):  # the operator would see "established"
    return s["mode"] == "clear" and not s["offline"]

def cannot(s):
    return s["mode"] == "blind" or s["offline"]

def at(t):
    prev = [s for s in S if s["t_now"] <= t]
    return prev[-1] if prev else None

out = []
for i, (t0, name) in enumerate(E):
    kind = name.split()[0]
    if kind in ("start", "end", "at-onset") or kind.endswith("-end") or kind.endswith("-check"):
        continue
    kind = kind.replace("-begin", "")
    # fault end: the matching -end event, else the next event
    t_end = None
    for t, n in E[i + 1:]:
        if n.startswith(kind + "-end") or n.startswith(kind + "-check"):
            t_end = t
            break
    t_next = next((t for t, n in E[i + 1:] if not n.startswith((kind + "-check", kind + "-end"))), None)
    after = [s for s in S if t0 < s["t_now"] <= (t_next or 1 << 62)]
    before = at(t0)
    det = next((s for s in after if cannot(s)), None)
    drop = next((s for s in after if not unsafe(s)), None)  # first state no longer "established"
    det_t = det["t_now"] if det else None
    # Faults with an end event (camera stall, frozen picture, slow reader): the fault lasts
    # until that event, and "established" must not be shown between detection and then.
    # Crash/hang/kill have no end: the fault lasts until the process is replaced, which is
    # the first state that is not "cannot assess" after detection ("back").
    back = next((s for s in after if det_t and s["t_now"] > det_t and not cannot(s)), None)
    lim = t_end if t_end and not name.startswith(("reader-", "gate-")) else (back["t_now"] if back else t0)
    # Counted from the fault's onset (t0), not from detection: "established" shown before the
    # gate noticed is still "established" over a faulty picture.
    unsafe_n = sum(1 for s in after if t0 < s["t_now"] < max(lim, det_t or 0) and unsafe(s))
    unsafe_ms = 0.0
    for a, b in zip(after, after[1:]):
        if unsafe(a) and a["t_now"] < max(lim, det_t or 0):
            unsafe_ms += (min(b["t_now"], max(lim, det_t or 0)) - a["t_now"]) / 1e6
    out.append({
        "fault": name,
        "shown_before": None if not before else ("offline" if before["offline"] else before["mode"]),
        "drop_ms": None if drop is None else round((drop["t_now"] - t0) / 1e6, 1),
        "detect_ms": None if det_t is None else round((det_t - t0) / 1e6, 1),
        "shown": None if not det else ("offline" if det["offline"] else "blind:%d" % det["blind"]),
        "established_shown_while_impaired": unsafe_n,
        "established_ms_from_onset": round(unsafe_ms, 1),
        "back_ms_after_fault_start": None if not back else round((back["t_now"] - t0) / 1e6, 1),
        "fault_ms": None if not t_end or name.startswith(("reader-", "gate-")) else round((t_end - t0) / 1e6, 1),
    })
summ = {}
for r in out:
    k = r["fault"].split()[0].replace("-begin", "")
    v = summ.setdefault(k, {"n": 0, "detected": 0, "detect_ms": [], "established_while_impaired": 0, "recovered": 0})
    v["n"] += 1
    if r["detect_ms"] is not None:
        v["detected"] += 1
        v["detect_ms"].append(r["detect_ms"])
    v["established_while_impaired"] += r["established_shown_while_impaired"]
    v["recovered"] += r["back_ms_after_fault_start"] is not None
print(json.dumps({"summary": summ, "faults": out, "states": len(S)}, indent=1))
