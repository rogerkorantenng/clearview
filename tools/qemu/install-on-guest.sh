#!/bin/sh
# Copy the x86_64 QNX build, its apk libraries, the model, HAM, the compiled runtime policy,
# the SLM configs, the sensor config and cv-probe to the QEMU quick-start image.
# Target layout: /data/clearview/{bin,lib,share,runs}. Works from a clean clone: everything it
# needs is in this repo (tools/libroot/runtime_libs.py) or in the SDK ($QNX_TARGET, secpolcompile, qcc).
#   source ~/qnx800/qnxsdp-env.sh; tools/qemu/install-on-guest.sh      (VM dir CV_VM, SSH port CV_PORT: tools/qemu/vm/theatre-env.sh)
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
. tools/qemu/vm/theatre-env.sh
B=build-qnx-x86_64
T=${TMPDIR:-/tmp}/clearview-deploy.$$
mkdir -p "$T"
: "${QNX_TARGET:?source ~/qnx800/qnxsdp-env.sh first}"
# 1. the runtime policy that load-policy.sh pushes (clearview.secpol merged with the QSTI additions)
secpolcompile -m -o "$B/secpol-qsti.bin" config/qnx/clearview.secpol config/qnx/qemu/guest-additions.secpol
# 2. cv-probe (confinement probe; needs -lsocket)
qcc -Vgcc_ntox86_64 -O2 -o "$B/cv-probe" tools/qemu/cv_probe.c -lsocket
qcc -Vgcc_ntox86_64 -O2 -o "$B/cv-hamprobe" tools/qemu/cv_hamprobe.c -lham
qcc -Vgcc_ntox86_64 -O2 -o "$B/cv-beatspoof" tools/qemu/cv_beatspoof.c
qcc -Vgcc_ntox86_64 -O2 -o "$B/cv-rcvid-probe" tools/qemu/cv_rcvid_probe.c
# 3. libraries the target lacks: list what the image has, then walk DT_NEEDED against the apk sysroot
"$ROOT/tools/qemu/vm/theatre-ssh.sh" 'ls /proc/boot /lib /usr/lib /system/lib 2>/dev/null' | grep -v ':$' | sort -u > "$T/target-libs.txt"
python3 -I tools/libroot/runtime_libs.py x86_64 $B/cv-gate $B/cv-reader $B/cv-scope $B/cv-state $B/cv-ham \
    $B/cv-replay $B/cv-monitor $B/cv-voice --target-libs "$T/target-libs.txt" --tar "$T/libs.tar" | tail -1
tar cf "$T/app.tar" -C $B cv-gate cv-reader cv-scope cv-state cv-ham cv-replay cv-monitor cv-voice cv-probe cv-hamprobe cv-beatspoof cv-rcvid-probe cv-spin cv-turncoat secpol-qsti.bin \
    -C "$ROOT/models" clearview_reader.onnx -C "$ROOT/assets" fonts -C "$ROOT/tools/qemu" target \
    -C "$ROOT/config/qnx/qemu" clearview-qemu.slm.xml clearview-qemu-secpol.slm.xml sensor-clearview.conf \
    -C "$QNX_TARGET/x86_64/usr/sbin" ham
tar rhf "$T/libs.tar" -C "$QNX_TARGET/x86_64/usr/lib" libham.so.2    # for cv-hamprobe
"$ROOT/tools/qemu/vm/theatre-root.sh" 'mkdir -p /data/clearview/bin /data/clearview/lib /data/clearview/share /data/clearview/runs && chown -R qnxuser /data/clearview'
"$ROOT/tools/qemu/vm/theatre-ssh.sh" 'cd /data/clearview && tar xf - -C lib' < "$T/libs.tar"
"$ROOT/tools/qemu/vm/theatre-ssh.sh" 'cd /data/clearview && mkdir -p stage && tar xf - -C stage && for f in cv-gate cv-reader cv-scope cv-state cv-ham cv-replay cv-monitor cv-voice cv-probe cv-hamprobe cv-beatspoof cv-rcvid-probe cv-spin cv-turncoat ham; do mv -f stage/$f bin/; done && rm -rf share/fonts && mv stage/fonts share/ && for f in clearview_reader.onnx secpol-qsti.bin clearview-qemu.slm.xml clearview-qemu-secpol.slm.xml sensor-clearview.conf; do mv -f stage/$f share/; done && cp -R stage/target/. bin/ && ls bin share' < "$T/app.tar"
rm -f "$T/libs.tar" "$T/app.tar" "$T/target-libs.txt"; rmdir "$T"
echo "deployed to $CV_VM (ssh port $CV_PORT)"
