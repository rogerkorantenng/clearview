# Record a demo session from ONE QEMU guest: its own display over QEMU VNC (guest_grab.py -> ffmpeg)
# and every command run over SSH with its output, both with host wall-clock timestamps, so the
# cut can line them up. Nothing is rendered here; term_frames.py turns the transcript into video.
#   python3 -I tools/record/demo_session.py <segment> <outdir>
# Segments: normal (unit 3, clip applier), faults (unit 2, drill from "established"),
#           security (after lockdown, as qnxuser), reboot (root reboot, policed stack returns),
#           proof (unit 3 live; the hostile-reader suite, then the held-out clip-moment replay on QNX).
import json, os, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
VM = os.path.join(ROOT, "tools", "qemu", "vm")
seg, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
VNC_PORT = int(os.environ.get("CV_VNC_PORT", "5946"))
log = open(os.path.join(out, seg + ".term.jsonl"), "a")

def note(kind, text, who=""):
    log.write(json.dumps({"t": time.time(), "kind": kind, "who": who, "text": text}) + "\n"); log.flush()

def run(cmd, who="root", show=None, timeout=300):
    note("cmd", show or cmd, who)
    helper = os.path.join(VM, "theatre-root.sh" if who == "root" else "theatre-ssh.sh")
    try:
        r = subprocess.run([helper, cmd], capture_output=True, text=True, timeout=timeout)
        txt = (r.stdout + r.stderr).rstrip("\n")
    except subprocess.TimeoutExpired as e:
        txt = ((e.stdout or b"").decode(errors="replace") + "\n[timed out after %d s]" % timeout).strip()
    note("out", txt, who)
    print(("# " if who == "root" else "$ ") + (show or cmd)); print(txt, flush=True)
    return txt

def run_fed(feed, cmd, show, timeout=600):
    """Like run(), but the host command `feed` is piped into the guest command (as qnxuser)."""
    note("cmd", show, "qnxuser")
    f = subprocess.Popen(feed, shell=True, stdout=subprocess.PIPE)
    r = subprocess.run([os.path.join(VM, "theatre-ssh.sh"), cmd], stdin=f.stdout, capture_output=True, text=True, timeout=timeout)
    f.stdout.close(); f.wait()
    txt = (r.stdout + r.stderr).rstrip("\n")
    note("out", txt, "qnxuser")
    print("$ " + show); print(txt, flush=True)
    return txt

grab = None
def start_grab(name, seconds):
    global grab
    mp4 = os.path.join(out, name + ".mp4")
    g = subprocess.Popen([sys.executable, "-I", os.path.join(ROOT, "tools/record/guest_grab.py"), "127.0.0.1", str(VNC_PORT),
                          "--fps", "15", "--seconds", str(seconds), "--times", os.path.join(out, name + ".times")],
                         stdout=subprocess.PIPE)
    f = subprocess.Popen(["ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "bgra", "-s", "1920x1080",
                          "-r", "15", "-i", "-", "-c:v", "libx264", "-preset", "veryfast", "-crf", "16", "-pix_fmt", "yuv420p", mp4],
                         stdin=g.stdout)
    grab = (g, f)
    note("grab-start", name)

def stop_grab():
    g, f = grab
    g.terminate(); g.wait(); f.wait()
    note("grab-stop", "")

def fetch(remote_dir, name):
    for f in ("state.jsonl", "events.txt"):
        r = subprocess.run([os.path.join(VM, "theatre-root.sh"), "cat %s/%s" % (remote_dir, f)], capture_output=True)
        open(os.path.join(out, "%s.%s" % (name, f)), "wb").write(r.stdout)

def pause(s):
    time.sleep(s)

def sync():  # host wall clock <-> target CLOCK_MONOTONIC (cv-state --now), midpoint of the round trip
    a = time.time()
    r = subprocess.run([os.path.join(VM, "theatre-ssh.sh"), "/data/clearview/bin/cv-state --now 2>/dev/null || LD_LIBRARY_PATH=/data/clearview/lib /data/clearview/bin/cv-state --now"],
                       capture_output=True, text=True)
    b = time.time()
    note("sync", json.dumps({"wall": (a + b) / 2, "rtt": b - a, "mono_ns": r.stdout.strip()}))

C = "cd /data/clearview && . bin/cv-env.sh && "
sync()
if seg == "normal":
    run(C + "CV_TYPED=1 CV_PRIO_ABLE=1 bin/cv-start.sh 3 > runs/start.out 2>&1; bin/monitor-start.sh; CV_DEMO=runs/normal bin/fault.sh follow",
        show="bin/cv-start.sh 3   # unit 3: Cholec80 video 39, clip applier enters")
    start_grab("normal", 110)
    run("uname -sr; pidin -f a_n | grep -E 'cv_|ham_t'", show="uname -sr; pidin -f a_n | grep -E 'cv_|ham_t'")
    pause(20)
    run("cat /dev/clearview/status")
    pause(30)
    for _ in range(16):
        run("sed -e 's/ intent=.*//' /dev/clearview/status", show="cat /dev/clearview/status")
        pause(2.5)
    pause(5)
    stop_grab()
    run(C + "CV_DEMO=runs/normal bin/fault.sh stop-follow", show="bin/fault.sh stop-follow")
    fetch("/data/clearview/runs/normal", "normal")
elif seg == "faults":
    run(C + "CV_TYPED=1 CV_PRIO_ABLE=1 bin/cv-start.sh 2 > runs/start.out 2>&1; rm -rf runs/demo; bin/fault.sh follow",
        show="bin/cv-start.sh 2   # unit 2: SAGES held-out clip; bin/fault.sh follow")
    start_grab("faults", 600)
    for f in ["stall", "frozen", "slow", "crash", "hang", "gate-kill"]:
        run(C + "bin/fault.sh wait-clear", show="bin/fault.sh wait-clear")
        pause(3)
        run(C + "bin/fault.sh " + f, show="bin/fault.sh " + f)
        pause(6)
    run(C + "bin/fault.sh stop-follow", show="bin/fault.sh stop-follow")
    pause(3)
    stop_grab()
    fetch("/data/clearview/runs/demo", "faults")
elif seg == "security":
    start_grab("security", 240)
    run(C + "bin/seal-image.sh 2>&1 | tail -6", show="bin/seal-image.sh")
    pause(2)
    run("id; sudo -n true; sudo -n reboot", who="qnxuser", show="id; sudo -n true; sudo -n reboot")
    run(C + "bin/cv-spin 4 63 3 2>&1 | head -6", who="qnxuser", show="bin/cv-spin 4 63 3   # 4 threads at FIFO 63")
    run(C + "bin/cv-hamprobe 2>&1 | head -4", who="qnxuser", show="bin/cv-hamprobe   # ham_connect as qnxuser")
    run(C + "on -T cv_reader_t -u 1102:521 bin/cv-hamprobe 2>&1 | head -4", show="on -T cv_reader_t -u 1102:521 bin/cv-hamprobe")
    run(C + "on -T cv_reader_t -u 1102:521 bin/cv-probe 2>&1 | head -6", show="on -T cv_reader_t -u 1102:521 bin/cv-probe")
    run("cat /dev/clearview/status | sed -e 's/ intent=.*//'", who="qnxuser", show="cat /dev/clearview/status")
    pause(5)
    stop_grab()
elif seg == "proof":
    run(C + "CV_TYPED=1 CV_PRIO_ABLE=1 bin/cv-start.sh 3 > runs/start.out 2>&1; bin/monitor-start.sh; rm -rf runs/proof; mkdir -p runs/proof; CV_DEMO=runs/proof bin/fault.sh follow",
        show="bin/cv-start.sh 3   # unit 3: Cholec80 video 39, clip applier enters")
    start_grab("proof", 150)
    pause(6)
    run(C + "on -T cv_reader_t -u 1102:521 bin/cv-turncoat --camera-unit 3 | grep -E '^(REFUSED|ALLOWED|CONTAINED)|^# [0-9]' | awk -F'\\t' '{print $1, $2, $4}'",
        show="on -T cv_reader_t -u 1102:521 bin/cv-turncoat")
    run("pidin -F '%a %N %U' | grep -E ' cv-(gate|reader) ' | sort -u; sed -e 's/ intent=.*//' /dev/clearview/status",
        show="pidin; cat /dev/clearview/status")
    pause(8)
    # Video 39, 120 s around its first clip (labelled at 835 s = 75 s into the excerpt), every 3rd
    # frame into cv-replay on the guest; awk prints each change of the gate's state.
    mp4 = os.path.join(ROOT, "data/cholec80/video39_clip_excerpt_from_760s.mp4")
    feed = "ffmpeg -v error -i %s -vf \"select='not(mod(n\\,3))',scale=854:480\" -vsync 0 -pix_fmt rgb24 -f rawvideo -" % mp4
    awk = ("awk '{match($0,/\"t\":[0-9.]+/); t=substr($0,RSTART+4,RLENGTH-4); match($0,/\"mode\":\"[a-z]+/); m=substr($0,RSTART+8,RLENGTH-8);"
           " match($0,/\"missing\":[0-9]+/); x=substr($0,RSTART+10,RLENGTH-10); match($0,/\"intent\":[0-9]+/); i=substr($0,RSTART+9,RLENGTH-9);"
           " k=m x i; if (k!=p && t>=60 && t<=90) printf \"t=%6.2f s  %-8s missing=%s intent=%s\\n\", t, m, x, i; p=k}'")
    run_fed(feed, ". /data/clearview/bin/cv-env.sh; cd /data/clearview; cv-replay --raw - --size 854x480 --fps 25 --raw-step 3 --threads 2 --model share/clearview_reader.onnx 2>/dev/null | " + awk,
            show="cv-replay --raw - --fps 25 --raw-step 3 < video39 excerpt   # surgeons: clip at t=75 s, no criterion shown")
    pause(45)
    stop_grab()
    run(C + "CV_DEMO=runs/proof bin/fault.sh stop-follow", show="bin/fault.sh stop-follow")
    fetch("/data/clearview/runs/proof", "proof")
elif seg == "reboot":
    start_grab("reboot", 150)
    run("pidin -f a_n | grep -cE 'cv_|ham_t'; shutdown -S reboot", show="shutdown -S reboot", timeout=20)
    t0 = time.time()
    while time.time() - t0 < 120:
        try:
            r = subprocess.run([os.path.join(VM, "theatre-root.sh"), "test -e /dev/clearview/status && grep -q mode= /dev/clearview/status && echo up"],
                               capture_output=True, text=True, timeout=8)
            if "up" in r.stdout: break
        except subprocess.TimeoutExpired:
            pass
        time.sleep(2)
    note("info", "root SSH answered and /dev/clearview/status exists %.1f s after the reboot command" % (time.time() - t0))
    run("date; pidin -f a_n | grep -E 'cv_|ham_t'; ls /proc/ham", show="date; pidin -f a_n | grep -E 'cv_|ham_t'; ls /proc/ham")
    run("sudo -n true; /data/clearview/bin/cv-spin 1 63 2 2>&1 | head -3", who="qnxuser", show="sudo -n true; bin/cv-spin 1 63 2")
    run("sed -e 's/ intent=.*//' /dev/clearview/status", show="cat /dev/clearview/status")
    pause(20)
    stop_grab()
sync()
note("done", seg)
