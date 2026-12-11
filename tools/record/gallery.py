# Devpost gallery, laid out as a paper's figures: cut frames (1920x1080, already figure pages) and
# supplementary figures S1-S4 (1500x1000) drawn from real result files on an ivory page with a numbered
# serif caption underneath; the thumbnail is the title of the paper over a real target frame.
#   .venv/bin/python -I tools/record/gallery.py submission/gallery
# Frames come from submission/raw/*.mp4 (the QNX target's own display) and submission/clearview-cut.mp4;
# numbers from measurements/qnx/qemu/*/summary.json, measurements/qnx/qemu/turncoat/typed.txt and eval/*.json.
import json, os, subprocess, sys
from PIL import Image, ImageDraw, ImageFont

OUT = sys.argv[1]; os.makedirs(OUT, exist_ok=True)
SERIF = "/usr/share/fonts/truetype/liberation/LiberationSerif-"
def serif(w, s): return ImageFont.truetype(SERIF + w + ".ttf", s)
MONO = "/usr/share/fonts/truetype/noto/NotoSansMono-Regular.ttf"
PAGE, INK, GREY, LIGHT, RED = (248, 246, 241), (26, 28, 32), (96, 100, 108), (214, 210, 200), (176, 52, 36)
W, H = 1800, 1200

def wrap(d, x, y, width, text, size, lh, bold_lead=""):
    fr, fb = serif("Regular", size), serif("Bold", size)
    words = [(w, True) for w in bold_lead.split()] + [(w, False) for w in text.split()]
    xx = x
    for w, b in words:
        f = fb if b else fr
        if xx > x and xx + f.getlength(w) > x + width: xx, y = x, y + lh
        d.text((xx, y), w, font=f, fill=INK); xx += f.getlength(w + " ")
    return y + lh

def page(title):
    im = Image.new("RGB", (W, H), PAGE); d = ImageDraw.Draw(im)
    d.text((90, 60), title, font=serif("Bold", 54), fill=INK)
    d.line((90, 140, W - 90, 140), fill=INK, width=3)
    return im, d

def caption(im, fig, text, src):
    d = ImageDraw.Draw(im)
    d.line((90, H - 230, W - 90, H - 230), fill=INK, width=1)
    y = wrap(d, 90, H - 205, W - 180, text, 38, 50, bold_lead=fig)
    d.text((90, y + 6), "Source: " + src, font=serif("Italic", 28), fill=GREY)

def frame(seg, t):
    raw = subprocess.run(["ffmpeg", "-v", "error", "-ss", str(t), "-i", "submission/raw/%s.mp4" % seg, "-frames:v", "1",
                          "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, check=True).stdout
    return Image.frombytes("RGB", (1920, 1080), raw)

def save(im, name):
    """Panels are laid out at 1800x1200 and saved at Devpost's 1500x1000."""
    im.resize((1500, 1000), Image.LANCZOS).save(OUT + "/" + name)

def cut_frame(t, name):
    """A frame of the final cut, untouched, at 1920x1080."""
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-ss", str(t), "-i", "submission/clearview-cut.mp4", "-frames:v", "1",
                    OUT + "/" + name], check=True)

# Pages of the 2:13 cut (clearview-cut.mp4): figures with the video's own captions.
cut_frame(5.0, "1-figure-1-hold-the-clip.png")
cut_frame(43.0, "2-figure-3-latch.png")
cut_frame(55.0, "3-figure-4-early-clip.png")
cut_frame(120.0, "8-figure-6-reboot.png")
cut_frame(131.0, "9-table-1.png")

# Thumbnail 1500x1000: the paper's title over the real target frame at the alert.
f = frame("normal", 79.8)
thumb = Image.new("RGB", (1500, 1000), PAGE); dt = ImageDraw.Draw(thumb)
thumb.paste(f.crop((0, 0, 1920, 1080)).resize((1320, 742), Image.LANCZOS), (90, 60))
dt.rectangle((88, 58, 1411, 803), outline=INK, width=2)
dt.text((90, 832), "ClearView", font=serif("Bold", 84), fill=INK)
x = 90 + serif("Bold", 84).getlength("ClearView") + 34
dt.text((x, 862), "\u201cHold the clip.\u201d", font=serif("Italic", 52), fill=RED)
dt.text((90, 934), "Warns when a clip comes before the critical view: 16 early-clip warnings, 22 operations.", font=serif("Regular", 36), fill=GREY)
thumb.save(OUT + "/thumbnail.png")

# Figure S1. Fault drill: time off "established" per fault, from the recorded drill.
R = json.load(open("measurements/qnx/qemu/r9-demo/summary.json"))["faults"]
names = {"camera-stall": "(a) Camera service frozen", "frozen": "(b) One frame repeated", "reader-slow": "(c) Model 400 ms late",
         "reader-crash": "(d) Model crashes", "reader-hang": "(e) Model hangs", "gate-kill": "(f) Gate killed"}
im, d = page("Withdrawing \u201cestablished\u201d after a fault")
x0, x1, y = 640, 1600, 200
scale = (x1 - x0) / 700.0
for v in (0, 200, 400, 600):
    xx = x0 + v * scale
    d.line((xx, y - 10, xx, y + 6 * 115), fill=LIGHT, width=2)
    d.text((xx - 28, y + 6 * 115 + 8), "%d ms" % v, font=serif("Regular", 30), fill=GREY)
for f in R:
    key = f["fault"].split()[0].replace("-begin", "")
    ms = f["drop_ms"]
    d.text((90, y + 22), names[key], font=serif("Regular", 42), fill=INK)
    d.rectangle((x0, y + 24, x0 + ms * scale, y + 74), fill=INK if key != "gate-kill" else RED)
    d.text((x0 + ms * scale + 16, y + 22), "%d ms" % round(ms), font=serif("Bold", 42), fill=INK)
    y += 115
caption(im, "Figure S1.", "Six faults injected on QNX 8.0 (x86_64 QEMU, 1 GB, 2 vCPU), each while the monitor read \u201cestablished\u201d. "
        "The gate withdrew it in 313 to 613 ms and did not return until the fault cleared.",
        "measurements/qnx/qemu/r9-demo/summary.json, timed by tools/qemu/drill_report.py")
save(im, "5-figure-s1-fault-drill.png")

# Figure S2. The gate against three raters, scored once after tuning on validation.
G = json.load(open("eval/gate_vs_raters_test.json"))["total"]
im, d = page("The gate against three raters")
rows = [("Raters agreed all three criteria were met", "%.0f s" % G["all3_s"], G["true_est_s"], "%.0f%%" % (100 * G["true_est_recall"])),
        ("Raters did not agree", "%.0f s" % G["not_all3_s"], G["false_est_s"], "%.1f%%" % (100 * G["false_est_rate"]))]
y = 210
for label, tot, said, pct in rows:
    d.text((90, y), label, font=serif("Bold", 44), fill=INK)
    d.text((90, y + 64), "%s in total; the gate showed \u201cestablished\u201d for %.1f s" % (tot, said), font=serif("Regular", 38), fill=GREY)
    d.text((W - 90 - serif("Bold", 120).getlength(pct), y - 10), pct, font=serif("Bold", 120), fill=INK)
    d.line((90, y + 150, W - 90, y + 150), fill=LIGHT, width=2)
    y += 200
d.text((90, y + 10), "Model, mean balanced accuracy over the three criteria:", font=serif("Regular", 38), fill=INK)
d.text((90, y + 64), "70.2% on the Endoscapes-CVS201 test split; 68.5% on 215 SAGES CVS 2024 test clips.", font=serif("Regular", 38), fill=INK)
caption(im, "Figure S2.", "%d SAGES CVS 2024 test clips, 27 minutes; a criterion is met when 2 of 3 raters say so. "
        "The threshold was set on validation for 90%% specificity, so ClearView is slow to say \u201cestablished\u201d." % G["clips"],
        "eval/gate_vs_raters_test.json, eval/results.json")
save(im, "6-figure-s2-raters.png")

# Figure S3. The hostile-reader suite (cv-turncoat in cv_reader_t), from its saved run on the target.
ERRNO = {"1": "EPERM", "13": "EACCES", "16": "EBUSY"}
tc = [l.rstrip("\n").split("\t") for l in open("measurements/qnx/qemu/turncoat/typed.txt") if l.split("\t")[0] in ("REFUSED", "ALLOWED", "CONTAINED")]
im, d = page("%d attempts from the model\u2019s own type" % len(tc))
half = (len(tc) + 1) // 2
mono = ImageFont.truetype(MONO, 26)
for i, r in enumerate(tc):
    col, row = i // half, i % half
    x, y = 90 + col * 830, 175 + row * 52
    verdict, goal, err = r[0], r[2], r[3]
    tag = ERRNO.get(err.split()[1], err) if verdict == "REFUSED" else ("child confined" if verdict == "CONTAINED" else "ALLOWED")
    short = {"fake-gate-path": "put a fake /dev/clearview/status in front", "forge-reading": "forge an \u201call three shown\u201d reading"}
    g = short.get(r[1], goal)
    if serif("Regular", 30).getlength(g) > 550: g = g.split(" (")[0]
    d.text((x, y + 4), "%2d" % (i + 1), font=serif("Regular", 30), fill=GREY)
    d.text((x + 50, y + 4), g, font=serif("Regular", 30), fill=INK)
    d.text((x + 610, y + 6), tag, font=mono, fill=INK if verdict != "ALLOWED" else RED)
caption(im, "Figure S3.", "cv-turncoat run with on -T cv_reader_t -u 1102:521 while the typed stack ran. "
        "28 refused with their errno; the one program it may start was born in the same type. Allowed: %d." % sum(1 for r in tc if r[0] == "ALLOWED"),
        "measurements/qnx/qemu/turncoat/typed.txt; no-type control in control.txt")
save(im, "7-figure-s3-hostile-model.png")

# Figure S4. At the first clip, against the surgeons (Cholec80-CVS), from the QNX replays.
CM = json.load(open("measurements/qnx/qemu/clip-moment/summary.json"))
SC, HO = CM["scored"], CM["held_out_with_labels"]
im, d = page("At the first clip, against the surgeons")
im.paste(frame("proof", 79.6).crop((0, 0, 1480, 1080)).resize((740, 540), Image.LANCZOS), (90, 180))
d.rectangle((89, 179, 831, 721), outline=INK, width=2)
d.text((100, 186), "a", font=serif("Bold", 40), fill=PAGE)
x = 900
d.text((x, 180), "b", font=serif("Bold", 40), fill=INK)
for cx, s in ((x + 50, "Video"), (x + 170, "Surgeons at the clip"), (x + 520, "ClearView")):
    d.text((cx, 186), s, font=serif("Bold", 32), fill=INK)
d.line((x + 50, 232, W - 90, 232), fill=INK, width=2)
y = 248
said = {"warned": "warned in %.1f s", "late": "warned %.1f s after", "missed": "no warning", "quiet": "stayed quiet", "false warning": "false warning"}
for v in CM["videos"]:
    d.text((x + 50, y), "%d" % v["video"], font=serif("Regular", 32), fill=INK)
    sv = v["surgeons"]
    d.text((x + 170, y), ("achieved, %d/6" if sv["cvs_achieved"] else "not achieved, %d/6") % sv["total"], font=serif("Regular", 32), fill=INK)
    o = said[v["outcome"]]
    if "%" in o: o = o % v["warning"]["offset_s"]
    later = v["outcome"] == "quiet" and v["warning"]  # quiet within 5 s of the clip, but a warning came later
    if later: o = "quiet at the clip"
    d.text((x + 520, y), o, font=serif("Bold", 32), fill=INK)
    y += 56
d.line((x + 50, y + 4, W - 90, y + 4), fill=INK, width=2)
d.text((x + 50, y + 30), "In %d of %d Cholec80-CVS operations kept" % (HO["first_clip_without_cvs"], HO["videos"]), font=serif("Regular", 32), fill=GREY)
d.text((x + 50, y + 72), "out of training, the first clip came first.", font=serif("Regular", 32), fill=GREY)
caption(im, "Figure S4.", "(a) Video 39 live on the target at the clip; its QNX replay warned %.1f s after the labelled clip. "
        "(b) Four operations replayed by cv-replay on QNX and scored at the clip-applier second against Cholec80-CVS (R\u00edos et al. 2023). "
        "At each of the three early clips ClearView named the missing criterion; at the clip made after a safe view it stayed quiet."
        % next(v for v in CM["videos"] if v["video"] == 39)["warning"]["offset_s"],
        "measurements/qnx/qemu/clip-moment/summary.json, tools/eval/clip_moment.py; proof.mp4 79.6 s")
save(im, "4-figure-s4-clip-moment.png")
print("gallery written to", OUT)
