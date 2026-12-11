On-target re-check after the selling features (cv-turncoat added, no change to the shipped processes),
2026-12-10, own VM ~/theatre-vm (overlay-1210.qcow2, cap20-1210 IFS, 1 GB / 2 vCPU).
Run as root on the target:
  CV_TYPED=1 CV_PRIO_ABLE=1 bin/cv-start.sh 2; bin/deputy-check.sh runs/sf-deputy.txt; bin/drill.sh runs/sf-drill 1
  python3 -I tools/qemu/drill_report.py measurements/qnx/qemu/selling-features/drill > measurements/qnx/qemu/selling-features/drill/report.txt
  deputy.txt   RESULT: PASS (victim alive, hung reader replaced)
  drill/       7/7 faults detected and recovered: camera stall 371 ms, frozen 401, reader slow 238, crash 312,
               hang 339 (to blind), gate hang 584 and gate kill 617 (to offline); "established" appears only
               between a fault's onset and its detection, as in the earlier drills.
