#!/bin/sh
# Rebuild the quick-start IFS with procnto -P <prio> (cap for threads without the priority ability).
#   tools/qemu/mkifs-cap.sh <workdir> [prio=20]    -> <workdir>/ifs-cap<prio>.bin
# dumpifs -x keeps the image's symlinks (cat -> toybox, ...); the image's own ifs.build declares
# them again as [type=link], so they stay links. procnto comes from the SDP (keeplinked needs it unlinked).
set -e
W=${1:?workdir}; P=${2:-20}; V=${CV_VM:-$HOME/theatre-vm}; O=$V/qsti/qemu/output
mkdir -p "$W/x" "$W/boot"
dumpifs -x -d "$W/x" "$O/ifs.bin" >/dev/null
cp -a "$W/x/proc/boot/." "$W/boot/"
mv "$W/boot/procnto-smp-instr" "$W/procnto-from-image"
# Under a low cap, stock random (-U 22:22 drops root, then asks for a seed thread above the cap)
# fails with EPERM and io-sock dies with it. Keep the cap and start random privileged instead.
sed -i 's|<SLM:args>-U 22:22 *-s /data/var/random/rnd-seed|<SLM:args>-s /data/var/random/rnd-seed|' "$W/boot/slm.cfg"
grep -q -- '-U 22:22' "$W/boot/slm.cfg" && { echo "random still drops root in slm.cfg" >&2; exit 1; }
python3 -I "$(dirname "$0")/ifs_cap_build.py" "$O/build/ifs.build" "$W/boot" "$QNX_TARGET/x86_64/boot/sys" "$P" > "$W/cap$P.build"
(cd "$W" && mkifs "cap$P.build" "ifs-cap$P.bin")
dumpifs "$W/ifs-cap$P.bin" | grep -c -- '->' | sed 's/^/symlinks in image: /'
