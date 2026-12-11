#!/bin/sh
# Push clearview's security policy on the running quick-start image (no policy at boot).
# Same recipe as the other QNX projects here: secpolpush reads /proc/boot/secpol.bin, so add a
# procmgr link to our compiled policy first. A reboot drops the policy again.
ln -sPf /data/clearview/share/secpol-qsti.bin /proc/boot/secpol.bin || exit 1
secpolpush || exit 1
echo "policy pushed"
