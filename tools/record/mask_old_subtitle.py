# Blank the monitor's old "Watching" subtitle.
# normal.mp4, faults.mp4 and reboot.mp4 were recorded before commit 668b687 changed the line
# under "Watching" from "Speaks only if..." to "Sounds only if..." (the monitor ships tones, not
# speech). Rather than show the old line, every frame whose subtitle starts with "Speaks" gets
# that one line filled with the band's own background. Nothing is drawn in its place; the rest
# of the frame is the untouched guest display. Frames are matched against the word "Speaks"
# cut from a known frame of normal.mp4, so "Sounds", alert and fault lines are never touched.
# theatre_cut.py applies it to every raw frame before the overlays. Standalone, on any 1080p cut:
#   .venv/bin/python -I tools/record/mask_old_subtitle.py in.mp4 out.mp4 [template.mp4 seconds]
import subprocess, sys
import numpy as np

W, H, FPS = 1920, 1080, 30
WORD = (985, 1020, 78, 200)          # y0, y1, x0, x1 of "Speaks" in the band
LINE = (980, 1024, 70, 1010)         # the whole subtitle line
BG_AT = (1000, 1700)                 # empty band pixel, same row
TEMPLATE = ("normal.mp4", 80.15)     # raw recording and second that show "Watching / Speaks only if ..."

def frame_at(path, t):
    raw = subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-ss", "%.3f" % t, "-i", path, "-frames:v", "1", "-f", "rawvideo",
                          "-pix_fmt", "rgb24", "-"], capture_output=True, check=True).stdout
    return np.frombuffer(raw, np.uint8).reshape(H, W, 3)

def template(path, t):
    y0, y1, x0, x1 = WORD
    return frame_at(path, t)[y0:y1, x0:x1].astype(np.int16)

def mask(f, tpl):
    """f: writable HxWx3 uint8 array. Blanks the old line in place; True if it did."""
    y0, y1, x0, x1 = WORD
    if np.abs(f[y0:y1, x0:x1].astype(np.int16) - tpl).mean() >= 6.0:
        return False
    ly0, ly1, lx0, lx1 = LINE
    f[ly0:ly1, lx0:lx1] = f[BG_AT[0], BG_AT[1]]
    return True

if __name__ == "__main__":
    SRC, DST = sys.argv[1], sys.argv[2]
    tpl = template(sys.argv[3], float(sys.argv[4])) if len(sys.argv) > 4 else template(SRC, 6.0)
    p = subprocess.Popen(["ffmpeg", "-nostdin", "-v", "error", "-i", SRC, "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], stdout=subprocess.PIPE)
    out = subprocess.Popen(["ffmpeg", "-nostdin", "-v", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", "%dx%d" % (W, H),
                            "-r", str(FPS), "-i", "-", "-c:v", "libx264", "-preset", "medium", "-crf", "17",
                            "-pix_fmt", "yuv420p", "-movflags", "+faststart", DST], stdin=subprocess.PIPE)
    i = masked = 0
    while True:
        b = p.stdout.read(W * H * 3)
        if len(b) < W * H * 3: break
        f = np.frombuffer(b, np.uint8).reshape(H, W, 3).copy()
        masked += mask(f, tpl)
        out.stdin.write(f.tobytes()); i += 1
    out.stdin.close(); out.wait()
    print("frames %d, masked %d" % (i, masked))
