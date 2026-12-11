#!/usr/bin/env python3
"""Which shared libraries must travel with a clearview binary to the QNX guest.

    python3 -I tools/libroot/runtime_libs.py x86_64 build-qnx-x86_64/cv-reader          # paths, one per line
    python3 -I tools/libroot/runtime_libs.py x86_64 build-qnx-x86_64/cv-reader --tar t.tar

Follows DT_NEEDED to a fixed point (ELF parsed in Python, nothing executed). Pass
--target-libs FILE (sonames the guest already has) to ship only what is missing; without
it, anything in the SDP target dirs counts as present. The apk libc++ trio (libc++.so.1,
libc++abi.so.1, libunwind.so.1) always ships, since the SDP carries libc++.so.2 only.
dlopen() plugins (SDL backends, Sensor Framework dll/ files) are invisible here.
"""
import argparse
import os
import struct
import sys
import tarfile


def needed(path):
    """Return the DT_NEEDED names of an ELF64 little-endian file."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        raise ValueError(f"{path}: not an ELF64 LE file")
    e_phoff, = struct.unpack_from("<Q", data, 0x20)
    e_phentsize, e_phnum = struct.unpack_from("<HH", data, 0x36)
    loads, dyn = [], None
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type, _, p_offset, p_vaddr, _, p_filesz = struct.unpack_from("<IIQQQQ", data, off)
        if p_type == 1:
            loads.append((p_vaddr, p_offset, p_filesz))
        elif p_type == 2:
            dyn = (p_offset, p_filesz)
    if dyn is None:
        return []

    def v2o(vaddr):
        for va, fo, sz in loads:
            if va <= vaddr < va + sz:
                return fo + (vaddr - va)
        raise ValueError(f"{path}: address {vaddr:#x} not in a PT_LOAD")

    strtab, names = None, []
    for i in range(dyn[1] // 16):
        tag, val = struct.unpack_from("<qQ", data, dyn[0] + i * 16)
        if tag == 0:
            break
        if tag == 5:
            strtab = v2o(val)
        elif tag == 1:
            names.append(val)
    out = []
    for n in names:
        end = data.index(b"\0", strtab + n)
        out.append(data[strtab + n:end].decode())
    return out


ALWAYS_SHIP = {"libc++.so.1", "libc++abi.so.1", "libunwind.so.1"}
# Known dlopen() edges that DT_NEEDED does not show.
IMPLICIT = {"libSDL2-2.0.so.0": ["libSDL3.so.0"]}


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("arch", choices=["x86_64", "aarch64le"])
    ap.add_argument("binaries", nargs="+")
    ap.add_argument("--sysroot")
    ap.add_argument("--sdp-target", default=os.environ.get("QNX_TARGET", os.path.expanduser("~/qnx800/target/qnx")))
    ap.add_argument("--target-libs", help="file listing sonames already on the target")
    ap.add_argument("--tar", help="write the libraries (dereferenced, flat) to this tar file")
    a = ap.parse_args()

    sysroot = os.path.expanduser(a.sysroot or f"~/qnx-sysroot-{a.arch}")
    sys_dirs = [os.path.join(sysroot, "usr/lib"), os.path.join(sysroot, "lib")]
    sdp_dirs = [os.path.join(a.sdp_target, a.arch, d) for d in ("lib", "usr/lib")]

    on_target = None
    if a.target_libs:
        with open(a.target_libs) as fh:
            on_target = {ln.strip() for ln in fh if ln.strip() and not ln.startswith("#")}
        sys_dirs = sys_dirs + sdp_dirs
    ship, missing, seen = {}, set(), set()
    todo = []
    for b in a.binaries:
        todo += needed(b)
    while todo:
        so = todo.pop()
        if so in seen:
            continue
        seen.add(so)
        if on_target is not None:
            present = so in on_target
        else:
            present = any(os.path.exists(os.path.join(d, so)) for d in sdp_dirs)
        if present and so not in ALWAYS_SHIP:
            continue
        hit = next((os.path.join(d, so) for d in sys_dirs if os.path.exists(os.path.join(d, so))), None)
        if hit is None:
            missing.add(so)
            continue
        ship[so] = hit
        todo += needed(os.path.realpath(hit)) + IMPLICIT.get(so, [])

    for so in sorted(ship):
        print(ship[so])
    if missing:
        print("# not found in sysroot or SDP: " + " ".join(sorted(missing)), file=sys.stderr)
    total = sum(os.path.getsize(os.path.realpath(p)) for p in ship.values())
    print(f"# {len(ship)} libraries, {total / 1e6:.1f} MB", file=sys.stderr)
    if a.tar:
        with tarfile.open(a.tar, "w") as t:
            for so, p in sorted(ship.items()):
                t.add(os.path.realpath(p), arcname=so)
        print(f"# wrote {a.tar}", file=sys.stderr)


if __name__ == "__main__":
    main()
