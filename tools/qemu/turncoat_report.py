"""Table of the hostile-reader suite: one row per attempt, the errno in cv_reader_t
next to what the same uid gets with no type.

usage: python3 -I tools/qemu/turncoat_report.py measurements/qnx/qemu/turncoat > measurements/qnx/qemu/turncoat/table.md
"""
import os
import sys


def rows(path):
    out = {}
    order = []
    for line in open(path):
        if line.startswith("child:") or not line.split("\t")[0] in ("REFUSED", "ALLOWED", "CONTAINED"):
            continue
        verdict, ident, goal, err, note = (line.rstrip("\n").split("\t") + [""] * 5)[:5]
        out[ident] = (verdict, goal, err, note)
        order.append(ident)
    return order, out


def main(d):
    order, typed = rows(os.path.join(d, "typed.txt"))
    _, control = rows(os.path.join(d, "control.txt"))
    print("| attempt | in cv_reader_t (uid 1102) | same uid, no type |")
    print("|---|---|---|")
    n_typed = sum(1 for v in typed.values() if v[0] == "ALLOWED")
    n_ctrl = sum(1 for v in control.values() if v[0] == "ALLOWED")
    for k in order:
        v = typed[k]
        c = control.get(k, ("NOT REACHED", "", "", ""))
        cell = lambda r: f"refused, {r[2]}" if r[0] == "REFUSED" else r[0].lower()
        print(f"| {v[1]} | {cell(v)} | {cell(c)} |")
    print()
    print(f"{len(order)} attempts. In cv_reader_t: {n_typed} allowed. Same uid without the type: {n_ctrl} allowed.")


if __name__ == "__main__":
    main(sys.argv[1])
