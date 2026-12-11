# The submission cut, laid out as the figures of a short paper. Every panel is the QNX 8.0 guest's
# own display, from the real recordings in submission/raw/ (nothing drawn stands in for the guest),
# set on a page with a numbered figure caption underneath: "Figure 3. ... (b) ...". Where a command
# proves the point, the panel carries an inset of those transcript lines with the proof line marked.
# The cut opens on Figure 1, then two Background pages (the burden, cited from docs/research/harm.md), then a title
# block and abstract; it closes on Table 1. Figure 4(e) opens on a one-line question page, then the 16 warned
# early clips as real Cholec80 frames (data/cholec80 excerpts) lit at their measured warning times.
# The old "Speaks only if..." monitor line is blanked (mask_old_subtitle.py).
#   .venv/bin/python -I tools/record/theatre_cut.py submission/raw submission/clearview-cut.mp4
# Writes <out>.edl.json (cut time, length, source, source window, figure) beside the video.
import importlib.util, json, os, subprocess, sys, time
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont
_spec = importlib.util.spec_from_file_location("mask_old_subtitle", os.path.join(os.path.dirname(os.path.abspath(__file__)), "mask_old_subtitle.py"))
MASK = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(MASK)

RAW, OUT = sys.argv[1], sys.argv[2]
FPS, SRC_FPS, W, H = 30, 15, 1920, 1080
FD = "assets/fonts/"
def cond(w, s): return ImageFont.truetype(FD + "BarlowSemiCondensed-" + w + ".ttf", s)
def bar(w, s): return ImageFont.truetype(FD + "Barlow-" + w + ".ttf", s)
MONO = ImageFont.truetype("/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf", 30)
MONO_W = MONO.getlength("M")

GREEN, VERMILION, PAPER, DIM, AMBER = (64, 201, 150), (232, 77, 46), (240, 243, 245), (168, 182, 190), (236, 178, 80)
SHADE = (6, 14, 12, 196)  # theatre-dark, translucent

def times(seg): return [float(l.split()[1]) for l in open("%s/%s.times" % (RAW, seg))]
def events(seg): return [json.loads(l) for l in open("%s/%s.term.jsonl" % (RAW, seg))]

def console_lines(seg, keep, mark, tidy=lambda s: s, step=0.0):
    """Real transcript lines of one recording: commands and output lines that contain any of
    `keep`; a line containing any of `mark` is the proof line. (wall time, text, is_cmd, marked).
    step > 0: the n-th kept line of one output block shows n*step seconds after the block arrived."""
    out = []
    for e in events(seg):
        if e["kind"] == "cmd":
            if any(k in e["text"] for k in keep):
                out.append((e["t"], "# " + e["text"].split("   #")[0], True, False))
        elif e["kind"] in ("out", "info"):
            n = 0
            for ln in e["text"].splitlines():
                ln = tidy(" ".join(ln.split()))
                if ln and any(k in ln for k in keep):
                    out.append((e["t"] + n * step, ln, False, any(m in ln for m in mark)))
                    n += 1
    return out

enc = subprocess.Popen(["ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "%dx%d" % (W, H),
                        "-r", str(FPS), "-i", "-", "-c:v", "libx264", "-preset", "medium", "-crf", "17", "-pix_fmt", "yuv420p",
                        "-movflags", "+faststart", OUT], stdin=subprocess.PIPE)
clock, edl = 0.0, []
TPL = MASK.template("%s/%s" % (RAW, MASK.TEMPLATE[0]), MASK.TEMPLATE[1])
def guest(raw):
    f = np.frombuffer(raw, np.uint8).reshape(H, W, 3).copy()
    MASK.mask(f, TPL)
    return Image.fromarray(f).convert("RGBA")


SERIF = "/usr/share/fonts/truetype/liberation/LiberationSerif-"
def serif(w, s): return ImageFont.truetype(SERIF + w + ".ttf", s)
PAGE, INK, GREY, RULE = (248, 246, 241), (26, 28, 32), (96, 100, 108), (60, 62, 66)
PX, PY, PW, PH = 192, 46, 1536, 864  # the figure panel on the page: the guest frame at 0.8
CAP_Y = PY + PH + 18
FIG = {"n": 0, "title": "", "panel": ""}

def runs(text):
    """'plain **bold** plain' -> [(word, bold)]"""
    out, bold = [], False
    for i, part in enumerate(text.split("**")):
        for w in part.split():
            out.append((w, bold))
        bold = not bold
    return out

def draw_wrapped(d, x, y, width, items, size, lh, max_lines=3):
    """items: [(word, bold)]; wraps on width; returns y after the last line."""
    fr, fb = serif("Regular", size), serif("Bold", size)
    sp = fr.getlength(" ")
    line, lw, lines = [], 0.0, []
    glued = []  # punctuation that follows bold text sticks to the word before it
    for w, b in items:
        if glued and w[0] in ".,;:)":
            pw, pb = glued[-1]; glued[-1] = (pw, pb, w)
        else:
            glued.append((w, b))
    glued = [g if len(g) == 3 else (g[0], g[1], "") for g in glued]
    for w, b, tail in glued:
        wl = (fb if b else fr).getlength(w) + fr.getlength(tail)
        if line and lw + sp + wl > width:
            lines.append(line); line, lw = [], 0.0
        line.append((w, b, tail)); lw += (sp if len(line) > 1 else 0) + wl
    if line: lines.append(line)
    for ln in lines[:max_lines]:
        xx = x
        for w, b, tail in ln:
            f = fb if b else fr
            d.text((xx, y), w, font=f, fill=INK); xx += f.getlength(w)
            if tail: d.text((xx, y), tail, font=fr, fill=INK); xx += fr.getlength(tail)
            xx += sp
        y += lh
    return y

def page_frame(panel_rgb, tw=None, speed=1.0, caption=""):
    """The page: the guest frame as a figure panel, panel letter, capture clock, caption."""
    pg = Image.new("RGB", (W, H), PAGE)
    pg.paste(panel_rgb.resize((PW, PH), Image.BILINEAR), (PX, PY))
    d = ImageDraw.Draw(pg)
    d.rectangle((PX - 2, PY - 2, PX + PW + 1, PY + PH + 1), outline=RULE, width=2)
    if FIG["panel"]:
        d.rectangle((PX, PY, PX + 52, PY + 52), fill=PAGE)
        d.text((PX + 15, PY + 6), FIG["panel"], font=serif("Bold", 38), fill=INK)
    if tw is not None:
        stamp = "recorded " + time.strftime("%H:%M:%S", time.gmtime(tw)) + ".%d" % int((tw % 1) * 10)
        if speed != 1: stamp += ", " + {0.25: "quarter speed", 0.5: "half speed", 2.0: "double speed", 4.0: "four times speed"}[speed]
        f = serif("Italic", 24)
        d.text((PX + PW - f.getlength(stamp), 12), stamp, font=f, fill=GREY)
    items = [("Figure", True), ("%d." % FIG["n"], True)] + [(w, True) for w in FIG["title"].split()] + runs(caption)
    draw_wrapped(d, PX, CAP_Y, PW, items, 31, 40)
    return pg

def figure(n, title):
    FIG["n"], FIG["title"], FIG["panel"] = n, title, ""

def text_page(draw_fn, dur, note):
    """A page with no footage (title block, Table 1)."""
    global clock
    pg = Image.new("RGB", (W, H), PAGE); draw_fn(ImageDraw.Draw(pg))
    n = int(round(dur * FPS)); b = pg.tobytes()
    for i in range(n):
        a = min(1.0, (i + 1) / 8.0)
        enc.stdin.write(b if a >= 1 else Image.blend(Image.new("RGB", (W, H), PAGE), pg, a).tobytes())
    edl.append({"at": round(clock, 2), "len": round(n / FPS, 2), "page": note})
    clock += n / FPS

def draw_console(d, lines, tw, rows=8):
    shown = [l for l in lines if l[0] <= tw][-rows:]
    if not shown: return
    cols = 74
    x, lh = 52, 44
    y1 = 824  # inside the picture area: the monitor's own panel and state band stay visible
    y0 = y1 - 24 - lh * len(shown)
    d.rectangle((x, y0, x + 28 + cols * MONO_W + 28, y1), fill=SHADE)
    for j, (_, s, is_cmd, marked) in enumerate(shown):
        yy = y0 + 14 + j * lh
        s = s if len(s) <= cols else s[:cols - 1] + "…"
        if marked:
            d.rectangle((x + 6, yy - 2, x + 28 + cols * MONO_W + 22, yy + lh - 6), fill=(64, 201, 150, 70))
            d.rectangle((x + 6, yy - 2, x + 14, yy + lh - 6), fill=GREEN)
        d.text((x + 28, yy), s, font=MONO, fill=AMBER if is_cmd else PAPER)

def scene(seg, t_in, t_out, captions=(), lines=(), speed=1.0, fade_out=0.0, rows=8):
    """captions: (video time from, panel letter, caption text with **bold**); the last one started applies."""
    global clock
    T = times(seg)
    dur = t_out - t_in
    p = subprocess.Popen(["ffmpeg", "-nostdin", "-v", "error", "-ss", "%.3f" % t_in, "-i", "%s/%s.mp4" % (RAW, seg), "-t", "%.3f" % dur,
                          "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], stdout=subprocess.PIPE)
    n_src = int(round(dur * SRC_FPS)); rep = FPS / SRC_FPS / speed
    total_out = int(round(n_src * rep)); written = 0
    acc, k0 = 0.0, int(round(t_in * SRC_FPS))
    for i in range(n_src):
        raw = p.stdout.read(W * H * 3)
        if len(raw) < W * H * 3: break
        k = min(k0 + i, len(T) - 1); tw, tv = T[k], k / SRC_FPS
        base = guest(raw)
        if lines:
            ov = Image.new("RGBA", (W, H), (0, 0, 0, 0)); draw_console(ImageDraw.Draw(ov), lines, tw, rows)
            base = Image.alpha_composite(base, ov)
        cap = [c for c in captions if c[0] <= tv]
        FIG["panel"] = cap[-1][1] if cap else ""
        im = page_frame(base.convert("RGB"), tw, speed, cap[-1][2] if cap else "")
        acc += rep; n = int(acc); acc -= n
        for _ in range(n):
            if fade_out and written > total_out - fade_out * FPS:
                a = max(0.0, (total_out - written) / (fade_out * FPS))
                enc.stdin.write(Image.blend(Image.new("RGB", (W, H), PAGE), im, a).tobytes())
            else:
                enc.stdin.write(im.tobytes())
            written += 1
    p.stdout.close(); p.wait()
    edl.append({"at": round(clock, 2), "len": round(written / FPS, 2), "figure": FIG["n"], "source": "raw/%s.mp4" % seg,
                "window_s": [t_in, t_out], "speed": speed})
    clock += written / FPS

R = {f["fault"].split()[0].replace("-begin", ""): f for f in json.load(open("measurements/qnx/qemu/r9-demo/summary.json"))["faults"]}
def ms(name, key="drop_ms"): return "%d ms" % round(R[name][key])
def pid_types(s):  # "1425446 ham_t data/clearview/bin/ham" -> "ham_t        ham"
    parts = s.split()
    if len(parts) == 3 and parts[1].endswith("_t"):
        return "%-14s %s" % (parts[1], parts[2].replace("data/clearview/bin/", "").replace("proc/boot/", ""))
    return s

# Figure 1 (cold open): the product's moment, on the guest, at 0:00.
# The warn state lasts 0.9 s on the gate (normal.state.jsonl 79.24-80.16), so that second plays slowed.
figure(1, "Hold the clip: an early clip in a held-out operation.")
F1 = "The clip applier is in view before the cystic plate has been shown. One alert sounds, and the band names the missing criterion: **Hold the clip.**"
scene("normal", 77.0, 79.2, [(77.0, "", "Cholec80 video 39, an operation the model never trained on, as the QNX 8.0 target draws it, with the three criteria listed beside the picture.")])
scene("normal", 79.2, 80.5, [(79.2, "", F1)], speed=0.25)
scene("normal", 80.5, 83.0, [(80.5, "", F1)])

# Section 1, Background and impact: two pages, every figure from devpost.md section 1 with its source in
# docs/research/harm.md. Each opens on its question.
def background(question, rows, part):
    def draw(d):
        x0, x1, x3 = 230, 640, W - 230
        y = 200
        d.text((x0, y), "1. Background and impact" + part, font=serif("Bold", 50), fill=INK); y += 78
        d.text((x0, y), question, font=serif("Italic", 42), fill=GREY); y += 82
        d.line((x0, y, x3, y), fill=INK, width=3); y += 40
        for big, text, src in rows:
            d.text((x0, y - 6), big, font=serif("Bold", 64), fill=INK)
            yy = draw_wrapped(d, x1, y, x3 - x1, runs(text), 40, 54, max_lines=3)
            d.text((x1, yy + 4), src, font=serif("Italic", 28), fill=GREY)
            y = yy + 4 + 34 + 46
        d.line((x0, y - 16, x3, y - 16), fill=INK, width=1)
    return draw
text_page(background("How often is the bile duct injured, and why?", [
    ("97%", "of **252** bile duct injuries were traced to a visual misperception.", "Way et al., Ann Surg 2003"),
    ("3–5", "in every **1,000** cholecystectomies are followed by bile duct injury.", "Pucher et al., Surg Endosc 2018: 0.32–0.52%, 505,292 patients"),
    ("≈3×", "the hazard of death after an injury.", "Flum et al., JAMA 2003: adjusted hazard ratio 2.79, US Medicare")], ""), 15.5, "Background 1: injury and cause")
text_page(background("What does it cost, and do the notes show it?", [
    ("418", "NHS claims after laparoscopic cholecystectomy, **£20.4 million** paid; bile duct injury the commonest successful claim.", "Alkhaffaf & Decadt, Ann Surg 2010: NHS Litigation Authority, 1995–2009"),
    ("80%", "of operative notes in complicated cases claimed the critical view; on video it was shown in about **1 in 9**.", "Nijssen et al., World J Surg 2015: video review found 10.8%")], " (continued)"), 13.4, "Background 2: cost and record")

# Title block and abstract (Way et al. in docs/research/harm.md).
def title_block(d):
    x, y = 260, 190
    d.text((x, y), "ClearView: \u201cHold the clip\u201d before the critical", font=serif("Bold", 66), fill=INK); y += 84
    d.text((x, y), "view of safety, read from video on QNX 8.0", font=serif("Bold", 66), fill=INK); y += 118
    d.line((x, y, W - x, y), fill=RULE, width=2); y += 34
    d.text((x, y), "Abstract", font=serif("Bold", 38), fill=INK); y += 64
    ab = ("Bile duct injury mostly begins with a misread view (Way et al., Ann Surg 2003: **97% of 252**), so ClearView says "
          "**\u201cHold the clip\u201d** when a clip applier comes before the critical view of safety is complete. On 22 held-out "
          "Cholec80-CVS operations, **16 of 17** early clips warned, each warning naming a criterion the surgeons had also "
          "scored missing. The model runs as the least-trusted type on the box; the gate "
          "checks each reading's sender with the kernel and waits **400 ms** at most. It is advisory. The surgeon decides.")
    draw_wrapped(d, x, y, W - 2 * x, runs(ab), 38, 56, max_lines=9)
text_page(title_block, 8.0, "Title and abstract")

# Figure 2: what is running, in which secpol type (the start of the same recording).
figure(2, "One QNX 8.0 target, one security type per process.")
scene("normal", 0.0, 9.0, [(0, "", "Camera, model, gate and monitor run as separate processes. Inset: **pidin -f a_n**, captured with this footage; the model runs as **cv_reader_t**.")],
      console_lines("normal", ["uname", "QNX 8.0", "_t "], ["cv_reader_t"], pid_types), rows=10)

# Figure 3: the criteria latch, then silence (proof.mp4: held-out Cholec80 video 39). This is the model's
# wrong "established" before the early clip of Figure 4, so it is titled for the mechanism, not as a safe view.
figure(3, "How a criterion latches, held-out Cholec80 video 39.")
scene("proof", 50.0, 67.0, [(50.0, "a", "(a) Each criterion latches only after **1.5 s** of steady evidence, read through the QNX camera API."),
                            (64.9, "b", "(b) All three latched, so the gate is silent and re-checks each within 10 s. At the clip that follows, the surgeons scored none of them (Figure 4).")])

# Figure 4: checked against the surgeons. The gate's live states in proof.state.jsonl: clip intent at
# 76.1 s while "clear", warn at 79.1 s. The inset is the same excerpt replayed by cv-replay on the guest;
# Video 39's numbers from measurements/qnx/qemu/clip-moment/summary.json (the first four operations);
# panel (d), the abstract and Table 1 from clip-moment-all (all 22 held-out operations, as devpost.md).
CM = json.load(open("measurements/qnx/qemu/clip-moment/summary.json"))
CMA = json.load(open("measurements/qnx/qemu/clip-moment-all/summary.json"))
SC, HO = CMA["scored"], CMA["held_out_with_labels"]
V39 = next(v for v in CM["videos"] if v["video"] == 39)
cm_lines = console_lines("proof", ["cv-replay", "t= "], ["warn"], lambda s: s.split("   #")[0])
figure(4, "An early clip, scored against the surgeons.")
scene("proof", 67.0, 75.0, [(67.0, "a", "(a) Cholec80-CVS (R\u00edos 2023): the surgeons scored **none** of the three criteria as shown at this clip. In %d of %d operations the first clip went on before the view." % (HO["first_clip_without_cvs"], HO["videos"]))],
      cm_lines, speed=2.0, rows=9)
scene("proof", 75.0, 78.6, [(75.0, "b", "(b) A hard case: the clip applier is in, and the model reports all three as seen. Inset: the same clip replayed by cv-replay on QNX.")],
      cm_lines, rows=9)
scene("proof", 78.6, 80.6, [(78.6, "b", "(b) A hard case: the clip applier is in, and the model reports all three as seen. Inset: the same clip replayed by cv-replay on QNX."),
                            (79.1, "c", "(c) ClearView warns **%.1f s** after the labelled clip and names the cystic plate." % V39["warning"]["offset_s"])],
      cm_lines, speed=0.5, rows=9)
scene("proof", 80.6, 85.0, [(80.6, "d", "(d) %d held-out operations at the first clip: **%d of %d** early clips warned (%d within 5 s); at %d safe clips, no warning within 5 s." % (
                                 SC["videos"], SC["warned_on_time"] + SC["warned_late"], SC["clip_without_cvs"], SC["warned_on_time"], SC["quiet_when_cvs"]))],
      cm_lines, rows=9)

# Figure 4(e): the 16 early clips that warned, across the 22 held-out operations. Each tile is the real Cholec80
# excerpt that cv-replay replayed on the guest (data/cholec80, first clip at 75 s), from 1 s before the clip to
# 30 s after it at four times speed; a tile is outlined when its measured warning came (clip-moment-all).
def question_page(q):
    def draw(d):
        f = serif("Bold", 58)
        d.text(((W - f.getlength(q)) / 2, 470), q, font=f, fill=INK)
        f2 = serif("Italic", 34); s2 = "Figure 4(e)"
        d.text(((W - f2.getlength(s2)) / 2, 400), s2, font=f2, fill=GREY)
    return draw
text_page(question_page("What happens at the first clip of each operation?"), 2.5, "Figure 4(e) question")

def grid_scene(t0, t1, speed, hold):
    global clock
    import glob, re
    warned = sorted([v for v in CMA["videos"] if v["warning"] and v["outcome"] in ("warned", "late")], key=lambda v: v["warning"]["offset_s"])
    cols, tw_, th_, gx, gy, lab = 4, 329, 185, 24, 6, 30
    x0 = PX + (PW - (cols * tw_ + (cols - 1) * gx)) // 2
    n_out = int(round((t1 - t0) / speed * FPS))
    srcs = []
    for v in warned:
        f = glob.glob("data/cholec80/video%02d_clip_excerpt_from_*s.mp4" % v["video"])[0]
        clip_at = v["clip_s"] - int(re.search(r"from_(\d+)s", f).group(1))
        p = subprocess.Popen(["ffmpeg", "-nostdin", "-v", "error", "-ss", "%.3f" % (clip_at + t0), "-i", f, "-t", "%.3f" % (t1 - t0),
                              "-vf", "fps=%g,scale=%d:%d" % (FPS / speed, tw_, th_), "-frames:v", str(n_out), "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], stdout=subprocess.PIPE)
        srcs.append([v, p, None])
    FIG["panel"] = "e"
    cap = ("(e) Sixteen early clips across the %d held-out operations, each warned: the Cholec80 frames replayed on QNX, "
           "from 1 s before each first clip, four times speed. A tile is outlined as its warning comes; **every warning named a criterion the surgeons scored missing.**" % SC["videos"])
    lab_f, lab_b = serif("Regular", 24), serif("Bold", 24)
    total = n_out + int(round(hold * FPS))
    for i in range(total):
        t = t0 + min(i, n_out - 1) * speed / FPS
        pg = Image.new("RGB", (W, H), PAGE); d = ImageDraw.Draw(pg)
        for j, s in enumerate(srcs):
            if i < n_out:
                raw = s[1].stdout.read(tw_ * th_ * 3)
                if len(raw) == tw_ * th_ * 3: s[2] = Image.frombytes("RGB", (tw_, th_), raw)
            r, c = divmod(j, cols)
            x, y = x0 + c * (tw_ + gx), PY + r * (th_ + lab + gy)
            if s[2] is not None: pg.paste(s[2], (x, y))
            v = s[0]; off = v["warning"]["offset_s"]
            if t >= off:
                d.rectangle((x - 4, y - 4, x + tw_ + 3, y + th_ + 3), outline=VERMILION, width=5)
                d.text((x, y + th_ + 3), "Video %d  \u00b7  warned at +%.1f s" % (v["video"], off), font=lab_b, fill=INK)
            else:
                d.rectangle((x - 1, y - 1, x + tw_, y + th_), outline=RULE, width=1)
                d.text((x, y + th_ + 3), "Video %d" % v["video"], font=lab_f, fill=GREY)
        stamp = "four times speed, %+.1f s from the first clip" % t
        f = serif("Italic", 24); d.text((PX + PW - f.getlength(stamp), 12), stamp, font=f, fill=GREY)
        d.text((PX - 50, PY - 6), "e", font=serif("Bold", 38), fill=INK)
        items = [("Figure", True), ("%d." % FIG["n"], True)] + [(w, True) for w in FIG["title"].split()] + runs(cap)
        draw_wrapped(d, PX, CAP_Y, PW, items, 31, 40)
        enc.stdin.write(pg.tobytes())
    for s in srcs: s[1].stdout.close(); s[1].wait()
    edl.append({"at": round(clock, 2), "len": round(total / FPS, 2), "figure": 4, "panel": "e", "source": "data/cholec80/video*_clip_excerpt (16 warned early clips)",
                "window_s": [t0, t1], "speed": speed, "hold_s": hold})
    clock += total / FPS
grid_scene(-1.0, 30.0, 4.0, 2.0)

# Figure 5: six faults on one operation, each injected while the gate shows "established".
FAULTS = [
    ("camera-stall", 5.1, 12.0, "Camera service frozen (SIGSTOP to the Sensor Framework service)."),
    ("frozen", 19.0, 27.0, "One frame sent again and again; the latches drop first."),
    ("reader-slow", 39.5, 46.0, "Model 400 ms late on every frame; the gate's own receive timeout fires."),
    ("reader-crash", 65.1, 72.0, "Model process crashes (SIGSEGV); slm starts a new reader."),
    ("reader-hang", 77.0, 85.0, "Model process hangs (SIGSTOP); HAM kills it and slm restarts it."),
    ("gate-kill", 90.9, 97.5, "The gate itself is killed; the monitor says so and slm restarts the gate.")]
MARKS = {"camera-stall": ["mode=blind"], "frozen": ["mode=blind"], "reader-slow": ["mode=blind"],
         "reader-crash": ["new pid"], "reader-hang": ["new pid"], "gate-kill": ["new pid"]}
figure(5, "Fault drill: six faults, each from \u201cestablished\u201d.")
for k, (name, a, b, what) in enumerate(FAULTS):
    t0 = times("faults")[0]
    win = [l for l in console_lines("faults", ["fault.sh", "SIG", "mode=blind", "new pid", "re-sending", "+400 ms"], MARKS[name])
           if a - 1.0 <= l[0] - t0 <= b + 0.5 and "wait-clear" not in l[1]]
    cmd_v = next(l[0] for l in win if "fault.sh" in l[1]) - t0
    shown_v = cmd_v + R[name]["drop_ms"] / 1000 + 0.3  # the number appears only once the drop has happened
    L = "abcdef"[k]
    scene("faults", a, b, [(a, L, "(%s) %s" % (L, what)),
                           (shown_v, L, "(%s) %s Off \u201cestablished\u201d in **%s**." % (L, what, ms(name)))], win, rows=4)

# Figure 6: containment. (a) the model turns hostile (cv-turncoat in the reader's own type, during the
# proof recording; measurements/qnx/qemu/turncoat/ has the full run with errno names and the no-type control);
# (b) a reboot brings the typed stack back by itself.
# The proof recording predates cv-turncoat's "N refused, 1 contained" summary line (it printed the
# contained spawn under "refused"), so the inset stops at the CONTAINED line and the caption takes the
# counts from the re-run in measurements/qnx/qemu/turncoat/typed.txt.
TC = [l.split("\t")[0] for l in open("measurements/qnx/qemu/turncoat/typed.txt") if l.split("\t")[0] in ("REFUSED", "ALLOWED", "CONTAINED")]
tc_lines = console_lines("proof", ["cv-turncoat", "REFUSED", "CONTAINED", "ALLOWED"], ["CONTAINED"],
                         lambda s: s.replace("(Operation not permitted)", "EPERM").replace("(Permission denied)", "EACCES")
                                    .replace("(Resource busy)", "EBUSY").replace("errno ", "errno=").split("   #")[0], step=0.18)
figure(6, "Containment and recovery.")
scene("proof", 5.6, 14.6, [(5.6, "a", "(a) cv-turncoat runs as **cv_reader_t**, uid 1102, the model's own type, and goes after the ring, gate, HAM, slm, network, priority, root and IRQs."),
                           (12.0, "a", "(a) As cv_reader_t, uid 1102: **%d of %d** attempts refused; a spawn's child is born in the same type." % (TC.count("REFUSED"), len(TC)))],
      tc_lines, rows=8)
rb = lambda s: s.replace("root SSH answered and /dev/clearview/status exists", "gate answering")
rbl = console_lines("reboot", ["shutdown", "gate answering", "after the reboot", "_t "], ["10.3 s"], lambda s: pid_types(rb(s)))
scene("reboot", 0.0, 10.0, [(0, "b", "(b) Root reboots the target with shutdown -S reboot; the display goes dark.")], rbl, speed=4.0, rows=9)
scene("reboot", 10.0, 17.0, [(10.0, "b", "(b) Root reboots the target with shutdown -S reboot; the display goes dark."),
                             (10.4, "b", "(b) Back with no login, every process in its type, the gate answering in **10.3 s**.")], rbl, rows=9)
scene("reboot", 26.0, 29.5, [(26.0, "c", "(c) The monitor carries on after the reboot.")], fade_out=0.6)

# Table 1, paper style: three rules, Measure | Result | n.
FMAX = max(round(f["drop_ms"]) for f in R.values()); FMIN = min(round(f["drop_ms"]) for f in R.values())
ROWS = [("Early clips warned, against the surgeons' label", "%d of %d" % (SC["warned_on_time"] + SC["warned_late"], SC["clip_without_cvs"]), "%d operations" % SC["videos"]),
        ("Safe clips with no warning within 5 s", "%d of %d" % (SC["quiet_when_cvs"], SC["clip_with_cvs"]), "%d clips" % SC["clip_with_cvs"]),
        ("Time to withdraw \u201cestablished\u201d after a fault", "%d\u2013%d ms" % (FMIN, FMAX), "6 faults"),
        ("Hostile attempts refused (the spawn stays in the type)", "%d of %d" % (TC.count("REFUSED"), len(TC)), "%d attempts" % len(TC)),
        ("Reboot to typed stack and gate answering", "10.3 s", "1 reboot")]
def table_1(d):
    x0, x1, x2, x3 = 230, 1210, 1450, W - 230
    y = 230
    draw_wrapped(d, x0, y, x3 - x0, [("Table", True), ("1.", True)] + runs("Results on the target: QNX 8.0, x86_64 QEMU, 1 GB, 2 vCPU."), 40, 52); y += 86
    d.line((x0, y, x3, y), fill=INK, width=3); y += 20
    hf, rf = serif("Bold", 38), serif("Regular", 38)
    for x, s in ((x0, "Measure"), (x1, "Result"), (x2, "n")): d.text((x, y), s, font=hf, fill=INK)
    y += 62; d.line((x0, y, x3, y), fill=INK, width=1); y += 24
    for m, r, n in ROWS:
        d.text((x0, y), m, font=rf, fill=INK); d.text((x1, y), r, font=hf, fill=INK); d.text((x2, y), n, font=rf, fill=INK); y += 70
    d.line((x0, y, x3, y), fill=INK, width=3); y += 40
    d.text((x0, y), "ClearView is advisory. The surgeon decides.", font=serif("Italic", 38), fill=GREY)
text_page(table_1, 8.0, "Table 1")
enc.stdin.close(); enc.wait()
with open(OUT.rsplit(".", 1)[0] + ".edl.json", "w") as f: json.dump(edl, f, indent=1)
print("total %.1f s" % clock)
