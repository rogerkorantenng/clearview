"""Compare host and QNX cv-replay timelines line by line (measurements/qnx/qemu/parity)."""
import glob, json, os, sys

d = sys.argv[1]
out = {"clips": {}, "total": {}}
tot = {"frames": 0, "decision_mismatch": 0, "say_mismatch": 0, "max_abs_p_diff": 0.0}
for h in sorted(glob.glob(os.path.join(d, "*.host.jsonl"))):
    cid = os.path.basename(h).split(".")[0]
    q = h.replace(".host.", ".qnx.")
    H = [json.loads(l) for l in open(h)]
    Q = [json.loads(l) for l in open(q)] if os.path.exists(q) else []
    n = min(len(H), len(Q))
    mm = sum(1 for a, b in zip(H, Q) if (a["mode"], a["blind"], a["crit"], a["missing"]) != (b["mode"], b["blind"], b["crit"], b["missing"]))
    sm = sum(1 for a, b in zip(H, Q) if (a["say"], a["spoke"]) != (b["say"], b["spoke"]))
    dp = max((abs(x - y) for a, b in zip(H, Q) for x, y in zip(a["p"], b["p"])), default=0.0)
    first = next((a["frame"] for a, b in zip(H, Q) if a["mode"] != b["mode"]), None)
    clear_h = sum(1 for a in H if a["mode"] == "clear")
    infer = sorted(b["infer_us"] for b in Q)
    out["clips"][cid] = {"host_frames": len(H), "qnx_frames": len(Q), "decision_mismatch": mm, "say_mismatch": sm,
                         "max_abs_p_diff": round(dp, 5), "first_mode_mismatch_frame": first, "clear_frames_host": clear_h,
                         "qnx_infer_us_median": infer[len(infer) // 2] if infer else None}
    tot["frames"] += n
    tot["decision_mismatch"] += mm + abs(len(H) - len(Q))
    tot["say_mismatch"] += sm
    tot["max_abs_p_diff"] = max(tot["max_abs_p_diff"], round(dp, 5))
tot["clips"] = len(out["clips"])
out["total"] = tot
print(json.dumps(out, indent=1))
