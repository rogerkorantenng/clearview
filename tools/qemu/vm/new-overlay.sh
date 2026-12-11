#!/bin/sh
# Make a fresh copy-on-write overlay on the pristine quick-start disk (extract it first with
# unpack_theatre_image.py <vmdir>/qsti). The QSTI disk itself is never written.
#   tools/qemu/vm/new-overlay.sh [overlay name, default overlay.qcow2]
set -e
. "$(dirname "$0")/theatre-env.sh"
D=$CV_VM/qsti/qemu/output
test -f "$D/disk-qemu.vmdk" || { echo "no $D/disk-qemu.vmdk: run unpack_theatre_image.py $CV_VM/qsti first"; exit 1; }
O=$CV_VM/${1:-overlay.qcow2}
test ! -e "$O" || { echo "$O exists; pick another name"; exit 1; }
qemu-img create -q -f qcow2 -b "$D/disk-qemu.vmdk" -F vmdk "$O"
echo "created $O"
