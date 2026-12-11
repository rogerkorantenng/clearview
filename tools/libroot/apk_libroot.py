#!/usr/bin/env python3
"""clearview's library root: the ONNX Runtime, SDL2 and camapi headers and libraries the
gate is compiled against, pulled from QNX's signed public apk repository (no apk-tools).

    python3 -I tools/libroot/apk_libroot.py x86_64            # fills ~/qnx-sysroot-x86_64
    python3 -I tools/libroot/apk_libroot.py aarch64le         # fills ~/qnx-sysroot-aarch64le
    python3 -I tools/libroot/apk_libroot.py x86_64 --dry-run  # print the resolved package set
    python3 -I tools/libroot/apk_libroot.py x86_64 --add <pkg>

Trust chain, in order: the repo key is pinned by SHA-256; each APKINDEX signature is
checked with that key; every .apk must match the index's control-segment SHA-1 and its
own .PKGINFO datahash before it is unpacked. Unpacking refuses absolute paths, `..`,
device nodes and links that leave the root, and never runs a package's install scripts.
A per-package file list under <root>/.qnx-sysroot/ lets a re-run skip what is already
in place and swap out packages whose version moved.

The packages are untrusted input: run with `python3 -I` from outside the root and cache.
"""
import argparse
import base64
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.error
import urllib.request
import zlib

BASE = "https://repo.oss.qnx.com"
KEY_NAME = "qnxosd.rsa.pub"
# SHA-256 of https://repo.oss.qnx.com/keys/qnxosd.rsa.pub as first fetched 2026-11-13.
# The key is only published on the repo host itself; this pin catches a later swap.
KEY_SHA256 = "f197bdaea749ff9f4d3705aeb4d8155d303190bf840f99de7514988054e41aa0"

# Earlier entries win ties on identical versions. OpenCV/SDL live only under 8.0.3,
# ONNX Runtime and the Sensor Framework only under 8.0.5.
DEFAULT_REPOS = ["8.0.5/qnx-extra", "8.0.5/extra", "8.0.5/core",
                 "8.0.3/qnx-extra", "8.0.3/extra", "8.0.3/core"]

DEFAULT_ROOTS = [
    "qnx-sf-camapi", "qnx-sf-sensor-dev", "qnx-sf-base-dev",
    "opencv-dev",
    "onnxruntime", "onnxruntime-dev",
    "sdl2-compat", "sdl2-compat-dev", "sdl3-dev",
    "sdl2-compat-static",  # SDL2Config.cmake hard-requires libSDL2.a / libSDL2_test.a
    # The apk C++ libraries are built against LLVM libc++ ABI v1 (libc++.so.1,
    # std::__1). The SDP's q++ uses libc++ ABI v2 (libc++.so.2, std::__2), so C++
    # APIs such as cv::dnn::readNet(std::string) only link against these headers.
    "libc++-dev", "liblocale-shim-dev", "libunwind-dev",
]
SKIP_PREFIX = ("python3",)

ARCH_ALIASES = {"x86_64": ("x86_64", "x86_64"), "aarch64": ("aarch64", "aarch64le"),
                "aarch64le": ("aarch64", "aarch64le")}


class SysrootError(Exception):
    pass


def log(msg):
    print(msg, flush=True)


# --------------------------------------------------------------------------- versions

_VTOK = re.compile(r"(\d+)|([a-z]+)|(_[a-z]+\d*)|(-r\d+)", re.I)


def vkey(v):
    """Approximate apk version ordering: numeric runs, letters, suffixes, -rN."""
    out = []
    for num, alpha, suf, rel in _VTOK.findall(v):
        if num:
            out.append((2, int(num), ""))
        elif alpha:
            out.append((1, 0, alpha))
        elif suf:
            # _alpha/_beta/_pre/_rc sort before the plain release; _p/_git after
            s = suf[1:].rstrip("0123456789")
            out.append((0 if s in ("alpha", "beta", "pre", "rc") else 3, 0, suf))
        else:
            out.append((4, int(rel[2:]), ""))
    return out


def vcmp(a, b):
    ka, kb = vkey(a), vkey(b)
    return (ka > kb) - (ka < kb)


def satisfies(ver, op, want):
    if not op:
        return True
    c = vcmp(ver, want)
    if op == "=":
        return c == 0
    if op == ">=":
        return c >= 0
    if op == "<=":
        return c <= 0
    if op == ">":
        return c > 0
    if op == "<":
        return c < 0
    if op in ("~", "~="):
        return ver == want or ver.startswith(want + ".") or ver.startswith(want + "-") or c == 0
    return True


_DEP = re.compile(r"^(!?)([^=<>~]+)(?:(=|>=|<=|>|<|~=|~)(.+))?$")


def parse_dep(d):
    m = _DEP.match(d)
    if not m:
        raise SysrootError(f"cannot parse dependency {d!r}")
    return bool(m.group(1)), m.group(2), m.group(3), m.group(4)


# --------------------------------------------------------------------------- gzip segments

def split_gzip(data):
    """Return (start, end) byte offsets of each concatenated gzip member."""
    out, pos = [], 0
    while pos < len(data):
        d = zlib.decompressobj(16 + zlib.MAX_WBITS)
        d.decompress(data[pos:])
        if not d.eof:
            raise SysrootError("truncated gzip segment")
        end = len(data) - len(d.unused_data)
        out.append((pos, end))
        pos = end
    return out


def gunzip_tar(blob):
    return tarfile.open(fileobj=io.BytesIO(zlib.decompress(blob, 16 + zlib.MAX_WBITS)), mode="r:")


# --------------------------------------------------------------------------- network

def fetch(url, timeout=120):
    req = urllib.request.Request(url, headers={"User-Agent": "qnx-sysroot/1"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return r.read()
    except urllib.error.HTTPError as e:
        raise SysrootError(f"HTTP {e.code} for {url}") from None
    except urllib.error.URLError as e:
        raise SysrootError(f"cannot reach {url}: {e.reason}") from None


def rsa_verify(pubkey_path, digest, sig, data, workdir):
    """Verify an apk v2 signature with the openssl CLI (no Python crypto dependency)."""
    sig_path = os.path.join(workdir, "sig.bin")
    dat_path = os.path.join(workdir, "data.bin")
    with open(sig_path, "wb") as f:
        f.write(sig)
    with open(dat_path, "wb") as f:
        f.write(data)
    r = subprocess.run(["openssl", "dgst", f"-{digest}", "-verify", pubkey_path,
                        "-signature", sig_path, dat_path], capture_output=True, text=True)
    os.remove(sig_path)
    os.remove(dat_path)
    return r.returncode == 0 and "Verified OK" in r.stdout


def get_key(cache):
    path = os.path.join(cache, KEY_NAME)
    if not os.path.exists(path):
        data = fetch(f"{BASE}/keys/{KEY_NAME}")
        if hashlib.sha256(data).hexdigest() != KEY_SHA256:
            raise SysrootError(f"{KEY_NAME} hash changed (expected {KEY_SHA256}); "
                               "refusing to trust it. Check the QNX repo announcement.")
        tmp = path + ".tmp"
        with open(tmp, "wb") as f:
            f.write(data)
        os.replace(tmp, path)
    with open(path, "rb") as f:
        if hashlib.sha256(f.read()).hexdigest() != KEY_SHA256:
            raise SysrootError(f"cached {path} does not match the pinned hash")
    return path


def check_signature(blob, keypath, what, workdir):
    """blob = signature segment + signed segment(s). Returns the offset of the signed part."""
    segs = split_gzip(blob)
    if len(segs) < 2:
        raise SysrootError(f"{what}: unsigned (one gzip segment)")
    with gunzip_tar(blob[segs[0][0]:segs[0][1]]) as t:
        sigs = [m for m in t.getmembers() if m.name.startswith(".SIGN.")]
        if not sigs:
            raise SysrootError(f"{what}: no .SIGN.* entry in first segment")
        m = sigs[0]
        sig = t.extractfile(m).read()
    if m.name.startswith(".SIGN.RSA256."):
        digest, key = "sha256", m.name[len(".SIGN.RSA256."):]
    elif m.name.startswith(".SIGN.RSA."):
        digest, key = "sha1", m.name[len(".SIGN.RSA."):]
    else:
        raise SysrootError(f"{what}: unsupported signature type {m.name}")
    if key != KEY_NAME:
        raise SysrootError(f"{what}: signed with unknown key {key}")
    signed = blob[segs[1][0]:segs[1][1]]
    if not rsa_verify(keypath, digest, sig, signed, workdir):
        raise SysrootError(f"{what}: RSA signature does not verify")
    return segs


# --------------------------------------------------------------------------- index

def load_index(repos, apk_arch, cache, keypath):
    """Return {name: [entry, ...]} and {provided-name: [entry, ...]} across repos."""
    pkgs, provides = {}, {}
    idx_dir = os.path.join(cache, "index")
    os.makedirs(idx_dir, exist_ok=True)
    for prio, repo in enumerate(repos):
        url = f"{BASE}/{repo}/{apk_arch}/APKINDEX.tar.gz"
        try:
            blob = fetch(url)
        except SysrootError as e:
            log(f"  warn: skipping repo {repo}: {e}")
            continue
        with tempfile.TemporaryDirectory(dir=idx_dir) as wd:
            segs = check_signature(blob, keypath, f"{repo}/{apk_arch}/APKINDEX", wd)
        with gunzip_tar(blob[segs[1][0]:segs[1][1]]) as t:
            text = t.extractfile("APKINDEX").read().decode("utf-8", "replace")
        n = 0
        for block in text.strip().split("\n\n"):
            f = {}
            for line in block.splitlines():
                if len(line) > 2 and line[1] == ":":
                    f.setdefault(line[0], line[2:])
            if "P" not in f or "V" not in f or "C" not in f:
                continue
            ent = dict(name=f["P"], ver=f["V"], repo=repo, prio=prio, csum=f["C"],
                       size=int(f.get("S", "0") or 0), deps=f.get("D", "").split(),
                       prov=f.get("p", "").split())
            pkgs.setdefault(ent["name"], []).append(ent)
            for p in ent["prov"]:
                provides.setdefault(p.split("=")[0], []).append(ent)
            n += 1
        log(f"  index {repo}/{apk_arch}: {n} entries, signature OK")
    if not pkgs:
        raise SysrootError("no repository index could be loaded")
    return pkgs, provides


def best(cands, op=None, want=None):
    ok = [c for c in cands if op is None or satisfies(c["ver"], op, want)]
    if not ok:
        return None
    # highest version, then earliest repo in --repos
    ok.sort(key=lambda c: (vkey(c["ver"]), -c["prio"]), reverse=True)
    return ok[0]


def resolve(roots, pkgs, provides):
    chosen, unresolved, why = {}, {}, {}
    todo = [(r, "(root)") for r in roots]
    while todo:
        dep, parent = todo.pop(0)
        neg, name, op, want = parse_dep(dep)
        if neg or name.startswith("/"):
            continue
        if name in pkgs:
            cands = pkgs[name]
            ent = best(cands, op, want)
        elif name in provides:
            ent = best(provides[name])
        else:
            unresolved.setdefault(dep, set()).add(parent)
            continue
        if ent is None:
            unresolved.setdefault(dep, set()).add(parent)
            continue
        if ent["name"].startswith(SKIP_PREFIX):
            continue
        prev = chosen.get(ent["name"])
        if prev is not None:
            if prev["ver"] != ent["ver"] and op == "=":
                if satisfies(prev["ver"], op, want):
                    continue
                # An exact pin from a later edge wins over an unpinned earlier pick.
                if why[ent["name"]][1]:
                    raise SysrootError(f"version conflict on {ent['name']}: "
                                       f"{prev['ver']} vs {want} (from {parent})")
            else:
                continue
        chosen[ent["name"]] = ent
        why[ent["name"]] = (parent, op == "=")
        for d in ent["deps"]:
            _, dn, _, _ = parse_dep(d)
            if ent["name"].endswith("-dev") and (dn.endswith("-dev") or dn.endswith("-headers")
                                                 or dn in ("pkgconfig", "openjpeg-tools")):
                continue
            todo.append((d, ent["name"]))
    return chosen, unresolved, {k: v[0] for k, v in why.items()}


# --------------------------------------------------------------------------- download + verify

def apk_filename(ent):
    return f"{ent['name']}-{ent['ver']}.apk"


def verify_apk(data, ent):
    """Check size, index checksum, and data hash. Returns the data segment bytes."""
    if ent["size"] and len(data) != ent["size"]:
        raise SysrootError(f"{apk_filename(ent)}: size {len(data)} != index {ent['size']}")
    segs = split_gzip(data)
    if len(segs) != 3:
        raise SysrootError(f"{apk_filename(ent)}: expected 3 gzip segments, got {len(segs)}")
    control = data[segs[1][0]:segs[1][1]]
    if not ent["csum"].startswith("Q1"):
        raise SysrootError(f"{apk_filename(ent)}: unknown index checksum form {ent['csum'][:4]}")
    got = "Q1" + base64.b64encode(hashlib.sha1(control).digest()).decode()
    if got != ent["csum"]:
        raise SysrootError(f"{apk_filename(ent)}: control checksum {got} != signed index {ent['csum']}")
    with gunzip_tar(control) as t:
        info = t.extractfile(".PKGINFO").read().decode("utf-8", "replace")
    m = re.search(r"^datahash = ([0-9a-f]{64})$", info, re.M)
    payload = data[segs[2][0]:segs[2][1]]
    if not m:
        raise SysrootError(f"{apk_filename(ent)}: .PKGINFO has no datahash")
    if hashlib.sha256(payload).hexdigest() != m.group(1):
        raise SysrootError(f"{apk_filename(ent)}: data segment sha256 does not match datahash")
    return payload


def download(ent, apk_arch, cache):
    pkg_dir = os.path.join(cache, "apk", ent["repo"].replace("/", "_"), apk_arch)
    os.makedirs(pkg_dir, exist_ok=True)
    path = os.path.join(pkg_dir, apk_filename(ent))
    if os.path.exists(path):
        with open(path, "rb") as f:
            data = f.read()
        try:
            return verify_apk(data, ent)
        except SysrootError as e:
            log(f"  cached copy bad ({e}); re-downloading")
            os.remove(path)
    url = f"{BASE}/{ent['repo']}/{apk_arch}/{apk_filename(ent)}"
    with tempfile.TemporaryDirectory(dir=pkg_dir, prefix=".dl-") as fresh:
        data = fetch(url, timeout=600)
        payload = verify_apk(data, ent)
        tmp = os.path.join(fresh, apk_filename(ent))
        with open(tmp, "wb") as f:
            f.write(data)
        os.replace(tmp, path)
    return payload


# --------------------------------------------------------------------------- safe extraction

def _inside(root, path):
    root = os.path.realpath(root)
    p = os.path.realpath(path)
    return p == root or p.startswith(root + os.sep)


def safe_members(tf, root):
    """Yield members that are safe to extract under root; raise on hostile ones."""
    for m in tf.getmembers():
        name = m.name
        if name.startswith(".") and "/" not in name:
            continue  # .PKGINFO, .SIGN.*, .pre-install etc. (control files)
        if m.type in (tarfile.XHDTYPE, tarfile.XGLTYPE):
            continue
        if name.startswith("/") or os.path.isabs(name):
            raise SysrootError(f"absolute path in package: {name}")
        parts = name.split("/")
        if ".." in parts:
            raise SysrootError(f"'..' in package path: {name}")
        if m.ischr() or m.isblk() or m.isfifo() or m.isdev():
            raise SysrootError(f"device/fifo entry in package: {name}")
        dest = os.path.join(root, name)
        if m.issym():
            target = m.linkname
            if os.path.isabs(target):
                # absolute in-target symlink (e.g. /usr/lib/libfoo.so.1): rebase into root
                resolved = os.path.join(root, target.lstrip("/"))
            else:
                resolved = os.path.join(os.path.dirname(dest), target)
            if not _inside(root, os.path.normpath(resolved)):
                raise SysrootError(f"symlink escapes sysroot: {name} -> {target}")
        elif m.islnk():
            if m.linkname.startswith("/") or ".." in m.linkname.split("/"):
                raise SysrootError(f"hard link escapes sysroot: {name} -> {m.linkname}")
        elif not (m.isfile() or m.isdir()):
            raise SysrootError(f"unsupported tar entry type {m.type!r}: {name}")
        if not _inside(root, os.path.normpath(os.path.dirname(dest))):
            raise SysrootError(f"path escapes sysroot through a symlink: {name}")
        yield m


def extract(payload, root):
    files = []
    with gunzip_tar(payload) as tf:
        members = list(safe_members(tf, root))
        for m in members:
            dest = os.path.join(root, m.name)
            # Re-check against the filesystem as it is now: links created by earlier
            # members (or earlier packages) can redirect a lexically safe path.
            if not _inside(root, os.path.dirname(dest)):
                raise SysrootError(f"path escapes sysroot through a symlink: {m.name}")
            if m.isdir():
                os.makedirs(dest, exist_ok=True)
                continue
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            if os.path.lexists(dest) and not os.path.isdir(dest):
                os.remove(dest)
            if m.issym():
                target = m.linkname
                if os.path.isabs(target):
                    # keep links relative so the sysroot is relocatable
                    target = os.path.relpath(os.path.join(root, target.lstrip("/")),
                                             os.path.dirname(dest))
                os.symlink(target, dest)
                if not _inside(root, dest):
                    os.remove(dest)
                    raise SysrootError(f"symlink resolves outside sysroot: {m.name} -> {m.linkname}")
            elif m.islnk():
                src = os.path.join(root, m.linkname)
                if not os.path.isfile(src):
                    raise SysrootError(f"hard link to missing file: {m.name} -> {m.linkname}")
                shutil.copy2(src, dest)
            else:
                src = tf.extractfile(m)
                with open(dest, "wb") as out:
                    shutil.copyfileobj(src, out)
                # data only: drop setuid/setgid/sticky, keep the owner rwx bits
                os.chmod(dest, (m.mode & 0o755) | 0o600)
            files.append(m.name)
    return files


# --------------------------------------------------------------------------- state

def state_paths(root):
    d = os.path.join(root, ".qnx-sysroot")
    return d, os.path.join(d, "installed.json")


def load_state(root):
    d, f = state_paths(root)
    if os.path.exists(f):
        with open(f) as fh:
            return json.load(fh)
    return {}


def save_state(root, state):
    d, f = state_paths(root)
    os.makedirs(d, exist_ok=True)
    tmp = f + ".tmp"
    with open(tmp, "w") as fh:
        json.dump(state, fh, indent=1, sort_keys=True)
    os.replace(tmp, f)


def remove_files(root, files):
    for rel in sorted(files, reverse=True):
        p = os.path.join(root, rel)
        if not _inside(root, os.path.dirname(p)):
            continue
        if os.path.islink(p) or os.path.isfile(p):
            os.remove(p)


# --------------------------------------------------------------------------- SDP check

def sdp_has(sdp_cpu_dir, soname):
    for sub in ("lib", "usr/lib"):
        if os.path.exists(os.path.join(sdp_cpu_dir, sub, soname)):
            return True
    return False


# --------------------------------------------------------------------------- main

def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("arch", choices=sorted(ARCH_ALIASES))
    ap.add_argument("--root", help="sysroot dir (default ~/qnx-sysroot-<qnx arch>)")
    ap.add_argument("--cache", help="apk cache dir (default ~/.cache/qnx-sysroot)")
    ap.add_argument("--repos", nargs="+", default=DEFAULT_REPOS,
                    help="repos in priority order, e.g. 8.0.5/extra 8.0.3/extra")
    ap.add_argument("--roots", nargs="+", default=DEFAULT_ROOTS, help="root packages")
    ap.add_argument("--add", action="append", default=[], help="extra root package (repeatable)")
    ap.add_argument("--sdp", default=os.path.expanduser("~/qnx800"), help="QNX SDP dir (read only)")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args(argv)

    apk_arch, qnx_arch = ARCH_ALIASES[a.arch]
    root = os.path.abspath(os.path.expanduser(a.root or f"~/qnx-sysroot-{qnx_arch}"))
    cache = os.path.abspath(os.path.expanduser(a.cache or "~/.cache/qnx-sysroot"))
    if _inside(root, cache) or _inside(cache, root):
        raise SysrootError("cache and sysroot must be separate directories")
    if os.path.realpath(os.getcwd()) in (os.path.realpath(root), os.path.realpath(cache)):
        raise SysrootError("do not run from inside the sysroot or cache")
    os.makedirs(cache, exist_ok=True)

    log(f"arch {apk_arch} (QNX {qnx_arch}); sysroot {root}; cache {cache}")
    keypath = get_key(cache)
    pkgs, provides = load_index(a.repos, apk_arch, cache, keypath)
    roots = list(a.roots) + list(a.add)
    missing_roots = [r for r in roots if parse_dep(r)[1] not in pkgs and parse_dep(r)[1] not in provides]
    chosen, unresolved, why = resolve(roots, pkgs, provides)

    sdp_cpu = os.path.join(a.sdp, "target", "qnx", qnx_arch)
    from_sdp, really_missing = [], []
    for dep, parents in sorted(unresolved.items()):
        _, name, _, _ = parse_dep(dep)
        if name.startswith("so:") and sdp_has(sdp_cpu, name[3:]):
            from_sdp.append(name)
        else:
            really_missing.append((dep, sorted(parents)))

    log(f"resolved {len(chosen)} packages")
    for n in sorted(chosen):
        e = chosen[n]
        log(f"  {n:45s} {e['ver']:16s} {e['repo']:16s} <- {why[n]}")
    if missing_roots:
        log("ROOT PACKAGES NOT IN ANY REPO: " + ", ".join(missing_roots))
    if from_sdp:
        log("satisfied by the SDP: " + " ".join(sorted(set(from_sdp))))
    if really_missing:
        log("not in the repos (expected to come from the target image / SDP):")
        for dep, parents in really_missing:
            log(f"  {dep:40s} needed by {', '.join(parents)}")
    if a.dry_run:
        return 0

    os.makedirs(root, exist_ok=True)
    state = load_state(root)
    if not state and any(x for x in os.listdir(root) if x != ".qnx-sysroot"):
        raise SysrootError(f"{root} has files but no install record; move it aside first")

    # drop packages no longer wanted
    for name in sorted(set(state) - set(chosen)):
        log(f"  remove {name} {state[name]['ver']}")
        remove_files(root, state[name]["files"])
        del state[name]
        save_state(root, state)

    total = len(chosen)
    for i, name in enumerate(sorted(chosen), 1):
        e = chosen[name]
        cur = state.get(name)
        if cur and cur["csum"] == e["csum"]:
            continue
        if cur:
            log(f"  [{i}/{total}] replace {name} {cur['ver']} -> {e['ver']}")
            remove_files(root, cur["files"])
        else:
            log(f"  [{i}/{total}] {name} {e['ver']} ({e['repo']}, {e['size'] // 1024} KiB)")
        payload = download(e, apk_arch, cache)
        files = extract(payload, root)
        state[name] = dict(ver=e["ver"], repo=e["repo"], csum=e["csum"], files=files)
        save_state(root, state)

    with open(os.path.join(root, "PACKAGES.txt"), "w") as out:
        out.write(f"# {apk_arch} sysroot from {BASE} repos: {' '.join(a.repos)}\n")
        for n in sorted(state):
            out.write(f"{n} {state[n]['ver']} {state[n]['repo']}\n")
        if really_missing:
            out.write("# unresolved (provide on target / from SDP):\n")
            for dep, parents in really_missing:
                out.write(f"#   {dep} <- {', '.join(parents)}\n")
    log(f"done: {len(state)} packages in {root}")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except SysrootError as e:
        print(f"error: {e}", file=sys.stderr)
        sys.exit(2)
    except KeyboardInterrupt:
        sys.exit(130)
