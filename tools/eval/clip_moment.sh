#!/bin/sh
# Held-out Cholec80 excerpts through cv-replay ON THE QNX TARGET (model + view check + gate,
# video clock), for the Cholec80-CVS clip-moment check (tools/eval/clip_moment.py).
# Each excerpt: 120 s around the first clip-applier second (tools/data/fetch_c80cvs_heldout.py),
# 25 fps, every 3rd frame as RGB24 over SSH into /data/clearview/bin/cv-replay.
#   CV_PORT=6022 tools/eval/clip_moment.sh [video number ...]      (default: every excerpt on disk)
# Output: measurements/qnx/qemu/clip-moment/videoNN.qnx.jsonl (+ input hash and line count in runs.txt)
set -e
cd "$(dirname "$0")/../.."
ROOT=$(pwd)
O=${CV_CLIP_OUT:-measurements/qnx/qemu/clip-moment}; mkdir -p $O
ARGS="--raw - --size 854x480 --fps 25 --raw-step 3 --threads 2"
for mp4 in data/cholec80/video*_clip_excerpt_from_*s.mp4; do
  tag=$(basename "$mp4" | cut -c1-7)
  if [ $# -gt 0 ]; then n=$(echo "$tag" | sed 's/video0*//'); case " $* " in *" $n "*) ;; *) continue;; esac; fi
  [ -s "$O/$tag.qnx.jsonl" ] && { echo "$tag: have"; continue; }
  fps=$(ffprobe -v error -select_streams v:0 -show_entries stream=r_frame_rate -of csv=p=0 "$mp4")
  [ "$fps" = "25/1" ] || { echo "$tag: fps $fps, skipped (script assumes 25)"; continue; }
  dec() { ffmpeg -v error -i "$mp4" -vf "select='not(mod(n\,3))',scale=854:480" -vsync 0 -pix_fmt rgb24 -f rawvideo -; }
  h=$(dec | sha256sum | cut -c1-16)
  dec | "$ROOT/tools/qemu/vm/theatre-ssh.sh" ". /data/clearview/bin/cv-env.sh; cd /data/clearview; cv-replay $ARGS --model share/clearview_reader.onnx 2>/dev/null" > $O/$tag.qnx.part
  mv $O/$tag.qnx.part $O/$tag.qnx.jsonl
  echo "$tag $(basename "$mp4") input-sha256 $h lines $(wc -l < $O/$tag.qnx.jsonl) $(date -u +%FT%TZ)" | tee -a $O/runs.txt
done
