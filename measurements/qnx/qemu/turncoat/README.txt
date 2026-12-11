Hostile-reader suite (selling feature 2), 2026-12-10, re-run 23:13 UTC after cv-turncoat learned to count the
spawn as "contained" rather than "refused" (summary line now "# 28 refused, 1 contained, 0 allowed"; every
attempt's result is the same as the earlier run). Own VM ~/theatre-vm (overlay-1210.qcow2, cap20-1210 IFS,
1 GB / 2 vCPU), typed stack up from the boot hook, policy pushed.

Command (host):
  CV_PORT=6022 tools/qemu/send-file.sh cv-turncoat
  CV_PORT=6022 tools/qemu/vm/theatre-root.sh '/data/clearview/bin/turncoat.sh /data/clearview/runs/turncoat 2'   (2 = the camera unit cv-scope holds on this boot)
  python3 -I tools/qemu/turncoat_report.py measurements/qnx/qemu/turncoat > measurements/qnx/qemu/turncoat/table.md

What runs: tools/qemu/cv_turncoat.cpp, started as root with
  on -T cv_reader_t -u 1102:521 cv-turncoat     (the reader's own type, uid and group, as slm starts cv-reader)
and again with no type (control.txt) so the table shows what the type adds.

  typed.txt    29 attempts: 28 refused with their errno; spawn is allowed but the child is born in
               cv_reader_t and runs the other 28 itself: 0 allowed. Summary: 28 refused, 1 contained, 0 allowed. exit 0.
  control.txt  same uid 1102, group 521, no type: TCP and UDP sockets open, and so does spawn
               (its child opens the sockets too). exit 3.
  before.txt / after.txt   gate status and the stack's pids around the run: the same six pids, the gate publishing throughout,
               and the gate's and the broker's own slog2 lines refusing the forged reading and the stolen beat.
  table.md     one row per attempt.
