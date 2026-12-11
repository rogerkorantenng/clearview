"""Rewrite the quick-start image's own ifs.build so mkifs can rebuild it from a
`dumpifs -x` tree (symlinks preserved), with one change: procnto gets -P <prio>,
which caps the priority any process without the priority ability can ask for.
  ifs_cap_build.py <ifs.build> <extracted proc/boot dir> <sdp boot/sys dir> <prio> > cap.build
Host paths in the original point at the vendor's build tree; every file the image
holds is under proc/boot in the extracted tree, so each host path is replaced by
its in-image name. Inline {...} blocks and [type=link] lines are kept as written.
"""
import re
import sys

src, boot, sysdir, prio = sys.argv[1:5]
out, depth = [], 0
for line in open(src):
    s = line.rstrip("\n")
    if depth == 0 and s.startswith("[search="):
        out.append(f"[search={boot}:{sysdir}]")
        continue
    if depth == 0 and re.match(r"^\s*(\[[^\]]*\]\s*)+$", s):  # attribute-only line
        out.append(s)
        continue
    if depth > 0 or "{" in s or s.lstrip().startswith("#") or not s.strip() or "type=link" in s:
        if "procnto-smp-instr" in s and depth > 0:
            s = s.replace("procnto-smp-instr ", f"procnto-smp-instr -P {prio} ", 1)
        depth += s.count("{") - s.count("\\{") - (s.count("}") - s.count("\\}"))
        out.append(s)
        continue
    m = re.match(r"^(\s*(?:\[[^\]]*\]\s*)*)(\S+?)\s*(?:=\s*(\S+))?\s*$", s)
    if not m:
        out.append(s)
        continue
    attrs, name, host = m.groups()
    if host is None:  # bare host path: lands at proc/boot/<basename>
        out.append(f"{attrs}{name.rsplit('/', 1)[-1]}")
    elif name.startswith("/"):
        out.append(s)
    else:
        out.append(f"{attrs}{name}={name}")
print("\n".join(out))
