#!/bin/sh
# Push rebuilt clearview binaries (names as arguments) to /data/clearview/bin on the VM.
cd "$(dirname "$0")/../.."
ROOT=$(pwd)
tar cf - -C build-qnx-x86_64 "$@" | "$ROOT/tools/qemu/vm/theatre-ssh.sh" "mkdir -p /data/clearview/stage && cd /data/clearview/stage && tar xf - && mv -f $* ../bin/ && echo pushed"
