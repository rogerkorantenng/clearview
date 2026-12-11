Broker and resmgr fixes, 2026-12-10, on VM ~/theatre-vm (overlay-1210.qcow2, cap20-1210 IFS, 1 GB / 2 vCPU).
  attack-p19-broker26/       fix 1: broker at FIFO 26; FIFO-19 login storm, reader keeps its pid (see its README.txt)
  reader-open-at-start.txt   fix 5: reader type resolved when the resource manager starts. Reader SIGSTOPped, gate
                             SIGKILLed; slm restarts the gate, which has had no reading yet (status mode=starting,
                             frame=0; the "readings logged" count is the gate's start-up line, which contains the word).
                             cv_reader_t open: Operation not permitted; cv_monitor_t open: reads.
  deputy.txt                 bin/deputy-check.sh after fixes 1, 4, 5: RESULT: PASS (victim alive, hung reader replaced)
  drill/                     bin/drill.sh <dir> 1 + tools/qemu/drill_report.py: 7/7 faults detected and recovered
                             (detect ms: camera stall 357, frozen 505, reader slow 295, crash 352, hang 360,
                              gate hang 506 -> offline, gate kill 622 -> offline); "established" only between onset and detection
