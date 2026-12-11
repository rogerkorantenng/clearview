Drill repeat, 2026-12-10, after the helper renames and the Barlow monitor font.
VM ~/theatre-vm overlay-1210.qcow2, cap20-1210 IFS (procnto -P 20), 1 GB / 2 vCPU, SSH 2266.
Fresh qcc build (cmake/nto-x86_64.toolchain.cmake, 0 warnings), tools/qemu/install-on-guest.sh,
old helper names removed from /data/clearview/bin, reboot: the boot hook brought the typed stack
back (cv-reader 25f uid 1102, cv-voice 35f uid 1106, cv-monitor 8r uid 1105), mode=clear.
  deputy.txt        bin/deputy-check.sh             RESULT: PASS (victim alive, hung reader replaced)
  policy-probe.txt  bin/policy-probe.sh             typed refusals; gate still answers
  drill/            bin/drill.sh <dir> 1 + tools/qemu/drill_report.py: 7/7 faults detected and recovered
                    (camera stall 361 ms, frozen 413, reader slow 308, crash 153, hang 204,
                     gate hang 521 -> offline, gate kill 621 -> offline)
