#!/bin/sh
# Real surgical footage -> uncompressed QuickTime for the Sensor Framework file_camera
# on the QNX 8.0 quick-start image (no H.264 playback there).
# The file_camera hands the stored bytes to camapi unchanged as CAMERA_FRAMETYPE_BGR8888
# (bytes B,G,R,A), so frames are written as ffmpeg "bgra" and the sample-description
# fourcc is patched to "raw ", as in the image's own simulator_camera.mov.
# 1024x576: the sensor service shares each frame buffer by page, and refuses (ENOMEM,
# "Cannot handle non-page-aligned blocks") a size whose w*h*4 is not a multiple of 4096,
# which 854x480 is not. 1024x576 at 10 fps is about 24 MB per second of video.
#   tools/qemu/make_clip.sh in.mp4 out.mov [seconds]
set -e
IN=$1; OUT=$2; SECS=${3:-90}
ffmpeg -nostdin -v error -y -i "$IN" -t "$SECS" -an -vf "scale=1024:576:flags=bicubic,fps=10" -c:v rawvideo -pix_fmt bgra "$OUT"
python3 -I - "$OUT" <<'PY'
import sys
p = sys.argv[1]
with open(p, "r+b") as f:
    size = f.seek(0, 2)
    base = max(0, size - (1 << 16))   # moov (with stsd) is at the end
    f.seek(base); tail = f.read()
    i = tail.find(b"stsd"); j = tail.find(b"BGRA", i)
    if i < 0 or j < 0 or j - i > 64:
        sys.exit("no BGRA sample description in " + p)
    f.seek(base + j); f.write(b"raw ")
PY
ls -l "$OUT"
