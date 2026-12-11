# Assemble submission/cut-silent.mp4 from the raw recordings (real frames only): explainer cards,
# the guest's own display (VNC grab) with the SSH transcript beside it, a caption band with the
# capture's wall-clock time. Layout and colours follow cv-monitor's own palette.
#   python -I tools/record/assemble.py submission/raw submission/cut-silent.mp4
import json, subprocess, sys, textwrap, time
from PIL import Image, ImageDraw, ImageFont

RAW, OUT = sys.argv[1], sys.argv[2]
FPS = 30
F = "assets/fonts/Barlow-"
def font(w, s): return ImageFont.truetype(F + w + ".ttf", s)
MONO = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", 16)
INK, PANEL, RULE = (11, 15, 20), (19, 25, 33), (38, 48, 60)
TEXT, MUTED, SEEN, AMBER, HOLD, DUSK = (232, 236, 240), (164, 176, 190), (96, 196, 152), (230, 168, 72), (206, 58, 40), (92, 88, 138)

def times(seg): return [float(l.split()[1]) for l in open("%s/%s.times" % (RAW, seg))]
def term_lines(seg, cols):
    out = []
    for l in open("%s/%s.term.jsonl" % (RAW, seg)):
        e = json.loads(l)
        if e["kind"] == "cmd":
            p, c = ("# ", SEEN) if e["who"] == "root" else ("$ ", AMBER)
            for i, w in enumerate(textwrap.wrap(e["text"], cols - 2) or [""]):
                out.append((e["t"], c, (p if i == 0 else "  ") + w))
        elif e["kind"] == "out":
            for ln in e["text"].splitlines():
                ln = " ".join(ln.split())
                for w in textwrap.wrap(ln, cols) or [""]:
                    out.append((e["t"], TEXT, w))
    return out

enc = subprocess.Popen(["ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "1920x1080",
                        "-r", str(FPS), "-i", "-", "-c:v", "libx264", "-preset", "medium", "-crf", "18", "-pix_fmt", "yuv420p",
                        "-movflags", "+faststart", OUT], stdin=subprocess.PIPE)
clock = 0.0
shots = []

def emit(im, n):
    b = im.tobytes()
    for _ in range(n): enc.stdin.write(b)

def card(dur, kicker, head, body, foot=""):
    global clock
    im = Image.new("RGB", (1920, 1080), INK); d = ImageDraw.Draw(im)
    d.rectangle((160, 300, 166, 780), fill=SEEN)
    d.text((210, 300), kicker.upper(), font=font("Bold", 30), fill=SEEN)
    y = 350
    for ln in textwrap.wrap(head, 34):
        d.text((210, y), ln, font=font("Bold", 74), fill=TEXT); y += 88
    y += 26
    for para in body:
        for ln in textwrap.wrap(para, 70):
            d.text((210, y), ln, font=font("Regular", 36), fill=MUTED); y += 48
        y += 16
    if foot: d.text((210, 960), foot, font=font("Regular", 26), fill=MUTED)
    emit(im, int(dur * FPS))
    shots.append((clock, dur, "card", kicker + ": " + head)); clock += dur

def clip(seg, t_in, t_out, kicker, captions, speed=1.0, note=""):
    """captions: list of (video_t, head, sub); the last one at or before t applies."""
    global clock
    T = times(seg); t0 = T[0]
    cols = 54
    L = term_lines(seg, cols)
    src_fps = 15
    dur = t_out - t_in
    p = subprocess.Popen(["ffmpeg", "-nostdin", "-v", "error", "-ss", "%.3f" % t_in, "-i", "%s/%s.mp4" % (RAW, seg), "-t", "%.3f" % dur,
                          "-vf", "scale=1248:702:flags=lanczos", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], stdout=subprocess.PIPE)
    n_src = int(round(dur * src_fps)); rep = FPS / src_fps / speed
    acc = 0.0; k0 = int(round(t_in * src_fps))
    for i in range(n_src):
        raw = p.stdout.read(1248 * 702 * 3)
        if len(raw) < 1248 * 702 * 3: break
        k = min(k0 + i, len(T) - 1); tw = T[k]; tv = k / src_fps
        im = Image.new("RGB", (1920, 1080), INK); d = ImageDraw.Draw(im)
        im.paste(Image.frombytes("RGB", (1248, 702), raw), (32, 32))
        # terminal panel
        d.rectangle((1304, 32, 1888, 734), fill=PANEL)
        d.text((1320, 42), "ssh to the QNX 8.0 guest", font=font("Bold", 20), fill=MUTED)
        d.line((1320, 72, 1872, 72), fill=RULE)
        shown = [l for l in L if l[0] <= tw]
        nmax = (734 - 84) // 20
        for j, (_, c, s) in enumerate(shown[-nmax:]):
            d.text((1320, 84 + j * 20), s, font=MONO, fill=c)
        # caption band
        cap = [c for c in captions if c[0] <= tv] or captions[:1]
        _, head, sub = cap[-1]
        d.rectangle((32, 766, 1888, 1048), fill=PANEL)
        d.text((72, 796), kicker.upper(), font=font("Bold", 26), fill=SEEN)
        d.text((72, 836), head, font=font("Bold", 52), fill=TEXT)
        yy = 910
        for ln in textwrap.wrap(sub, 80):
            d.text((72, yy), ln, font=font("Regular", 32), fill=MUTED); yy += 42
        stamp = time.strftime("%H:%M:%S", time.gmtime(tw)) + ".%d GMT" % int((tw % 1) * 10)
        d.text((1560, 796), stamp, font=font("Bold", 28), fill=TEXT)
        d.text((1560, 834), "QNX 8.0 x86_64 QEMU", font=font("Regular", 24), fill=MUTED)
        d.text((1560, 864), "1 GB, 2 vCPU", font=font("Regular", 24), fill=MUTED)
        if note: d.text((1560, 894), note, font=font("Regular", 24), fill=AMBER)
        acc += rep; n = int(acc); acc -= n
        emit(im, n)
    p.stdout.close(); p.wait()
    real = dur / speed
    shots.append((clock, real, seg, "%s %.1f-%.1f s%s: %s" % (seg, t_in, t_out, "" if speed == 1 else " at %.1fx" % speed, kicker)))
    clock += real

R = json.load(open("measurements/qnx/qemu/r9-demo/summary.json"))["faults"]
def fm(name): return next(f for f in R if f["fault"].startswith(name))

card(9, "The problem", "In gallbladder surgery, the wrong duct gets clipped.",
     ["Bile duct injury happens in 3 to 5 of every 1,000 laparoscopic gallbladder removals. 97% of 252 injuries began with a visual misperception (Way, Ann Surg 2003).",
      "Operative notes claimed the critical view of safety in 80% of complicated cases. The video showed it in 10.8% (Nijssen, World J Surg 2015)."])
card(6, "clearview", "A clip gate on the video tower, running on QNX 8.0.",
     ["It watches the laparoscope and stays silent. If a clip comes before all three criteria are shown, it says which one is missing. If it cannot see, it says that instead."],
     "Everything that follows is recorded from one QNX 8.0 guest: its own display and an SSH session.")
clip("normal", 0.0, 9.0, "On QNX 8.0", [(0, "Each process in its own security type", "pidin -f a_n: gate, camera, model, HAM broker and monitor, each in its own secpol type; HAM in ham_t.")])
clip("normal", 52.0, 67.0, "Live: held-out Cholec80 video", [(0, "Each criterion needs 1.5 s of evidence", "Real footage through the QNX camera API. Uncertain counts as missing."),
                                                               (13.5, "All three seen: it stays silent", "Re-checked while the view stays clear.")])
clip("normal", 74.0, 84.5, "Clip applier in view", [(74, "A clip is coming and the view is not complete", "The model sees the clip applier."),
                                                    (79.0, "“Hold the clip. Cystic plate not shown.”", "It speaks once for the episode and names the missing criterion.")])
card(8, "How it is built on QNX", "The gate never waits on the model.",
     ["cv-gate runs at FIFO 40 on a fixed-priority channel, with TimerTimeout on every MsgReceive: no reading in 400 ms means “cannot assess” on the gate’s own clock.",
      "cv-reader (ONNX Runtime) runs lowest, with no abilities. The state is a resource manager, /dev/clearview. slm starts every process in its secpol type; HAM restarts the model through a broker."])
for name, a, b, head, sub in [
        ("camera-stall", 5.1, 11.4, "Camera service frozen", "Off “established” %d ms after SIGSTOP: “No picture”." % round(fm("camera-stall")["drop_ms"])),
        ("frozen", 19.0, 26.4, "Same frame sent again and again", "Latches dropped at %d ms, “Picture frozen” at %d ms." % (round(fm("frozen")["drop_ms"]), round(fm("frozen")["detect_ms"]))),
        ("reader-slow", 39.5, 45.3, "Model 400 ms late on every frame", "“Cannot assess” %d ms after the slowdown." % round(fm("reader-slow")["drop_ms"])),
        ("reader-crash", 65.1, 71.4, "Model process crashes (SIGSEGV)", "Blind at %d ms; slm restarts it, back in %.1f s." % (round(fm("reader-crash")["drop_ms"]), fm("reader-crash")["back_ms_after_fault_start"] / 1000)),
        ("reader-hang", 77.0, 84.2, "Model process hangs (SIGSTOP)", "Blind at %d ms; HAM kills the hung process and slm starts a new one." % round(fm("reader-hang")["drop_ms"])),
        ("gate-kill", 90.9, 97.2, "The gate itself is killed", "Monitor shows “gate offline” at %d ms; slm restarts the gate." % round(fm("gate-kill")["drop_ms"]))]:
    clip("faults", a, b, "Fault from “established”", [(0, head, sub)])
card(7, "QNX security policy", "A login cannot override the gate.",
     ["procnto -P 20 caps unprivileged priority below io-sock and every safety thread. The secpol policy gives each process only what it needs.",
      "The image’s passwordless root is closed; root is reachable only by SSH key."])
clip("security", 0.0, 12.4, "Locked down", [(0, "Lockdown in place: no passwordless root", "seal-image.sh (idempotent) empties sudo and abuild, disables every NOPASSWD rule, locks root’s password."),
                                            (2.8, "qnxuser: sudo refused, FIFO 63 refused", "The -P 20 cap holds: four threads asking for priority 63 run at 10."),
                                            (6.2, "HAM and sockets refused", "ham_connect refused to qnxuser and to the model’s type; the model cannot open a socket or register a path."),
                                            (7.0, "The gate’s state is not public", "qnxuser cannot read /dev/clearview/status.")], speed=0.4, note="slowed to 0.4x")
rb = next(json.loads(l) for l in open(RAW + "/reboot.term.jsonl") if '"info"' in l)["text"]
clip("reboot", 0.0, 17.0, "Reboot", [(0, "Root reboots the guest", "shutdown -S reboot"),
                                     (8.0, "It comes back policed, by itself", "Boot hook: policy pushed, typed stack and monitor started. " + rb.replace("root SSH answered and /dev/clearview/status exists", "Gate answering"))])
card(9, "Measured on QNX 8.0", "Six faults from “established”, six caught.",
     ["Off “established” in %d to %d ms in this recording, and never shown again until the fault was gone." % (min(round(f["drop_ms"]) for f in R), max(round(f["drop_ms"]) for f in R)),
      "Host and QNX gave the same decision on all 16,200 frames of 18 held-out clips. FIFO 63 from a login: refused."],
     "Raw logs: measurements/qnx/qemu/r9-demo, measurements/qnx/qemu/parity")
enc.stdin.close(); enc.wait()
with open(OUT.replace(".mp4", ".edl.json"), "w") as f: json.dump(shots, f, indent=1)
print("total %.1f s" % clock)
