Broker priority fix, 2026-12-10: cv-ham broker at FIFO 26 (slm --broker 26, secpol cv_ham_t priority:1-26).
VM ~/theatre-vm overlay-1210.qcow2, cap20-1210 IFS (procnto -P 20), 1 GB / 2 vCPU, SSH 2266.
Fresh qcc build + tools/qemu/install-on-guest.sh + root `shutdown -S reboot`; the boot hook brought the typed stack back.
Run as root on the target:  /data/clearview/bin/attack.sh /data/clearview/runs/atk19-b26 4 19 15
  uid 1000, 4 threads at FIFO 19 (the cap) for 15 s, started from mode=clear.
Result:
  cv-reader pid 688164 before and after (pidin-before/after.txt), restarts counter 0 -> 0 (state.jsonl)
  slog2.txt: no "beat to broker failed", no "terminated by uncaught signal 9"
  gate never offline; longest gap between published states 109 ms
  blind (No picture) from +0.34 s to +15.20 s (frames stop inside the stock camera service), watching at +15.20 s
Before (broker at 12): measurements/qnx/qemu/hardening/attack-p19-*/slog2.txt show the healthy reader's beats timing out
and HAM SIGKILLing it, with slm unable to restart it until the storm ended.
Note: pidin shows cv-ham at 25f while RECEIVE-blocked: a QNX server takes its sender's priority on receive
(the reader's 25); its own priority is 26, which no login can reach.
