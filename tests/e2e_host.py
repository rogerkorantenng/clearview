"""End-to-end replay test on the Linux host adapter.

Runs the real processes (cv-gate, cv-voice with a dummy audio device,
cv-reader with the real model, cv-scope playing a real SAGES clip) under
cv-launch, then injects the three faults the gate exists for and measures how
long the gate takes to say so:
  1. picture lost      (cv-scope stops publishing)   -> blind / no picture
  2. reader too slow   (cv-reader stalls 400 ms)     -> blind / running behind
  3. reader crashes    (cv-reader aborts)            -> blind / restarting, then recovers
Writes eval/e2e_host.json. Host numbers only: nothing here is a QNX measurement.

usage: python3 tests/e2e_host.py [--model models/clearview_reader.onnx] [--video clip.mp4]
"""
import argparse
import json
import os
import signal
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, "build")
# Fetched by `python3 tools/data/fetch_sages_clips.py --demo` (CC BY-NC 4.0, not committed).
DEFAULT_VIDEO = os.path.join(ROOT, "data/demo/144fef8d-eaed-48ac-ba3b-a7a214e95f42.mp4")
NO_SIGNAL, READER_DOWN, LATE, FROZEN = 1, 2, 3, 7


def state():
    out = subprocess.run([os.path.join(BUILD, "cv-state")], capture_output=True, text=True, timeout=5).stdout
    return json.loads(out) if out.strip() else None


def pid_of(name):
    out = subprocess.run(["pgrep", "-x", name], capture_output=True, text=True).stdout.split()
    return int(out[0]) if out else None


def wait_for(pred, timeout):
    t0 = time.monotonic()
    while time.monotonic() - t0 < timeout:
        s = state()
        if s and pred(s):
            return time.monotonic() - t0, s
        time.sleep(0.01)
    return None, state()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--model", default=os.path.join(ROOT, "models/clearview_reader.onnx"))
    ap.add_argument("--video", default=DEFAULT_VIDEO)
    args = ap.parse_args()
    if not os.path.exists(args.model):
        print(f"FAIL: missing {args.model} (the model ships in models/)")
        return 2
    if not os.path.exists(args.video):
        # The clip is CC BY-NC and not in the repo; ctest reports 77 as "Skipped", never as a pass.
        print(f"SKIP: no clip at {args.video} (run: python3 tools/data/fetch_sages_clips.py --demo)")
        return 77
    for name in ("cv-launch", "cv-scope", "cv-reader", "cv-gate", "cv-voice", "cv-monitor"):
        subprocess.run(["pkill", "-x", name])  # leftovers from an aborted run
    time.sleep(0.3)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", CLEARVIEW_TRACE=tempfile.mktemp(suffix=".csv"))
    launch = subprocess.Popen([os.path.join(BUILD, "cv-launch"), "--video", args.video, "--loop", "--model",
                               args.model, "--no-monitor"], cwd=ROOT, env=env, stdout=subprocess.DEVNULL,
                              stderr=subprocess.PIPE, text=True)
    results, failures = {}, []

    def check(cond, what):
        print(("ok   " if cond else "FAIL ") + what, flush=True)
        if not cond:
            failures.append(what)

    try:
        t0 = time.monotonic()
        while pid_of("cv-scope") is None and time.monotonic() - t0 < 10:
            time.sleep(0.05)
        dt, s = wait_for(lambda s: s["readings"] > 60, 20)
        check(dt is not None, "pipeline produces readings")
        check(s is not None and s["mode"] in ("watching", "clear", "warn"), f"normal mode after start ({s and s['mode']})")
        base = state()
        time.sleep(5)  # clean running period: latency is measured here, before any fault
        results["clean_period_end_ns"] = time.monotonic_ns()

        # 1. picture lost
        scope = pid_of("cv-scope")
        os.kill(scope, signal.SIGUSR1)
        t_cut = time.monotonic()
        dt, s = wait_for(lambda s: s["mode"] == "blind" and s["blind"] == NO_SIGNAL, 3)
        results["picture_lost_to_blind_s"] = dt
        check(dt is not None and dt < 0.70, f"picture lost -> 'no picture' within 0.70 s (took {dt})")
        dt, s = wait_for(lambda s: s["say"] == 3 and s["say_seq"] > base["say_seq"], 4)
        results["picture_lost_to_cant_see_spoken_s"] = None if dt is None else time.monotonic() - t_cut
        check(dt is not None, "says 'I can't see the field' while the picture stays lost")
        os.kill(scope, signal.SIGUSR1)
        dt, s = wait_for(lambda s: s["mode"] != "blind", 3)
        results["picture_back_to_normal_s"] = dt
        check(dt is not None, "recovers when the picture returns")

        # 2. reader too slow
        reader = pid_of("cv-reader")
        os.kill(reader, signal.SIGUSR1)
        dt, s = wait_for(lambda s: s["mode"] == "blind" and s["blind"] == LATE, 4)
        results["reader_stall_to_blind_s"] = dt
        check(dt is not None and s["blind"] == LATE, f"stalled reader -> blind, 'running behind' ({s and s['blind']})")
        results["reader_stall_blind_reason"] = s and s["blind"]
        os.kill(reader, signal.SIGUSR1)
        dt, s = wait_for(lambda s: s["mode"] != "blind", 4)
        check(dt is not None, "recovers when the reader keeps up again")

        # 3. reader crash
        before = state()["restarts"]
        os.kill(pid_of("cv-reader"), signal.SIGUSR2)
        dt, s = wait_for(lambda s: s["blind"] == READER_DOWN and s["degraded"], 3)
        results["reader_crash_to_restarting_s"] = dt
        check(dt is not None, "crash -> 'safety check restarting'")
        dt, s = wait_for(lambda s: s["mode"] != "blind" and s["restarts"] > before, 15)
        results["reader_crash_to_recovered_s"] = dt
        check(dt is not None, "reader restarted and the gate is back")
        time.sleep(1.5)
        check(not state()["degraded"], "'degraded' clears after steady readings")
        # 4. frozen picture (the same frame keeps arriving with new timestamps)
        os.kill(pid_of("cv-scope"), signal.SIGUSR2)
        dt, s = wait_for(lambda s: s["mode"] == "blind" and s["blind"] == FROZEN, 4)
        results["frozen_picture_to_blind_s"] = dt
        check(dt is not None, f"frozen picture -> blind, 'picture frozen' (took {dt})")
        os.kill(pid_of("cv-scope"), signal.SIGUSR2)
        dt, s = wait_for(lambda s: s["mode"] != "blind", 4)
        check(dt is not None, "recovers when the picture moves again")

        # 5. the gate itself hangs: consumers must call it offline, not show its last state
        gate_pid = pid_of("cv-gate")
        os.kill(gate_pid, signal.SIGSTOP)
        t0 = time.monotonic()
        dt = None
        while time.monotonic() - t0 < 3:
            s = state()
            if s and s["offline"]:
                dt = time.monotonic() - t0
                break
            time.sleep(0.02)
        results["gate_hang_to_offline_s"] = dt
        check(dt is not None and dt < 1.0, f"hung gate -> 'safety gate offline' within 1 s (took {dt})")
        os.kill(gate_pid, signal.SIGCONT)
        dt, s = wait_for(lambda s: not s["offline"], 3)
        check(dt is not None, "gate back online after SIGCONT")
        results["final_state"] = state()
    finally:
        launch.send_signal(signal.SIGINT)
        try:
            launch.wait(10)
        except subprocess.TimeoutExpired:
            launch.kill()

    lat = subprocess.run([sys.executable, os.path.join(ROOT, "tools/latency/frame_timing_report.py"), env["CLEARVIEW_TRACE"],
                          "--before-ns", str(results.get("clean_period_end_ns", 0))],
                         capture_output=True, text=True).stdout
    results["latency"] = json.loads(lat) if lat.strip() else None
    if results["latency"] and results["latency"]["capture_to_gate_decision"]:
        p99 = results["latency"]["capture_to_gate_decision"]["p99_ms"]
        check(p99 < 250, f"capture -> gate decision p99 under the 250 ms reading deadline, fault-free period ({p99:.1f} ms)")
    results["failures"] = failures
    os.makedirs(os.path.join(ROOT, "eval"), exist_ok=True)
    json.dump(results, open(os.path.join(ROOT, "eval", "e2e_host.json"), "w"), indent=1)
    print("FAILED" if failures else "PASSED", len(failures))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
