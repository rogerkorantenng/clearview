# Turn a recorded SSH transcript (<seg>.term.jsonl from demo_session.py) into a terminal-panel video
# that lines up frame for frame with the VNC grab (<seg>.times): frame k shows every command and
# output line whose host timestamp is at or before frame k's capture time. Text only, as logged.
#   python -I tools/record/term_frames.py <rawdir> <seg> <out.mp4> [W H]
import json, subprocess, sys, textwrap
from PIL import Image, ImageDraw, ImageFont

raw, seg, out = sys.argv[1], sys.argv[2], sys.argv[3]
W, H = (int(sys.argv[4]), int(sys.argv[5])) if len(sys.argv) > 5 else (600, 1000)
times = [float(l.split()[1]) for l in open("%s/%s.times" % (raw, seg))]
ev = [json.loads(l) for l in open("%s/%s.term.jsonl" % (raw, seg))]
mono = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf", 17)
INK, PANEL, TEXT, MUTED, SEEN, AMBER = (11, 15, 20), (16, 21, 28), (226, 232, 238), (150, 162, 176), (96, 196, 152), (230, 168, 72)
cols = (W - 32) // int(mono.getlength("M") + 0.5)
LH = 22

lines = []  # (t, colour, text)
for e in ev:
    if e["kind"] == "cmd":
        prompt = "# " if e["who"] == "root" else "$ "
        who = "root" if e["who"] == "root" else "qnxuser"
        for i, w in enumerate(textwrap.wrap(e["text"], cols - 2) or [""]):
            lines.append((e["t"], SEEN if who == "root" else AMBER, (prompt if i == 0 else "  ") + w))
    elif e["kind"] == "out":
        for ln in e["text"].splitlines():
            ln = " ".join(ln.split()) if ln.startswith(" ") else ln.rstrip()
            for w in textwrap.wrap(ln, cols) or [""]:
                lines.append((e["t"], TEXT, w))

def frame(t):
    im = Image.new("RGB", (W, H), PANEL)
    d = ImageDraw.Draw(im)
    d.text((16, 12), "ssh  QNX 8.0 guest  (x86_64 QEMU)", font=mono, fill=MUTED)
    d.line((16, 40, W - 16, 40), fill=(38, 48, 60), width=1)
    shown = [l for l in lines if l[0] <= t]
    n = (H - 60) // LH
    for i, (_, c, s) in enumerate(shown[-n:]):
        d.text((16, 52 + i * LH), s, font=mono, fill=c)
    return im

ff = subprocess.Popen(["ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "%dx%d" % (W, H),
                       "-r", "15", "-i", "-", "-c:v", "libx264", "-preset", "veryfast", "-crf", "18", "-pix_fmt", "yuv420p", out],
                      stdin=subprocess.PIPE)
last_key, last = None, None
for t in times:
    key = sum(1 for l in lines if l[0] <= t)
    if key != last_key:
        last = frame(t).tobytes(); last_key = key
    ff.stdin.write(last)
ff.stdin.close(); ff.wait()
print("wrote", out, len(times), "frames")
