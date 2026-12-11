#!/usr/bin/env python3
# Reader hang under the policy (run as root): SIGSTOP the reader N times, time until slm
# shows a new cv-reader pid (HAM, via the cv-ham broker's missed beats, SIGKILLs it).
import os, signal, subprocess, sys, time
def reader_pid():
    out = subprocess.run(["pidin", "-F", "%a %N"], capture_output=True, text=True).stdout
    for line in out.splitlines():
        f = line.split()
        if len(f) == 2 and f[1].endswith("cv-reader"):
            return int(f[0])
    return 0
n = int(sys.argv[1]) if len(sys.argv) > 1 else 3
for i in range(1, n + 1):
    old = reader_pid()
    while old == 0:
        time.sleep(0.2); old = reader_pid()
    time.sleep(6)  # let the restarted reader beat and the broker re-arm
    t0 = time.monotonic()
    os.kill(old, signal.SIGSTOP)
    print(f"hang {i}: SIGSTOP pid {old} at {time.strftime('%H:%M:%S')}", flush=True)
    new = old
    while new in (0, old) and time.monotonic() - t0 < 15:
        time.sleep(0.05); new = reader_pid()
    dt = (time.monotonic() - t0) * 1000
    print(f"hang {i}: {'KILLED+RESTARTED new pid %d after %.0f ms' % (new, dt) if new not in (0, old) else 'NOT restarted in 15 s'}", flush=True)
    if new in (0, old):
        os.kill(old, signal.SIGCONT)
