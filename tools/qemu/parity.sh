#!/bin/sh
# Host vs QNX parity on the held-out SAGES test clips: the same RGB24 bytes (every
# 3rd frame, ffmpeg) go through the host cv-replay and the QNX cv-replay (model +
# view check + gate, video clock). Output: measurements/qnx/qemu/parity/<clip>.{host,qnx}.jsonl
#   tools/qemu/parity.sh [clip-id-prefix ...]
set -e
cd "$(dirname "$0")/../.."
ROOT=$(pwd)
O=${CV_PARITY_OUT:-measurements/qnx/qemu/parity}; mkdir -p $O
ARGS="--raw - --size 854x480 --fps 30 --raw-step 3 --threads 2"
for mp4 in data/sages_clips/test/*.mp4; do
  id=$(basename "$mp4" .mp4 | cut -c1-8)
  if [ $# -gt 0 ]; then case " $* " in *" $id "*) ;; *) continue;; esac; fi
  fps=$(ffprobe -v error -select_streams v:0 -show_entries stream=r_frame_rate -of csv=p=0 "$mp4")
  [ "$fps" = "30/1" ] || { echo "$id: fps $fps, skipped (script assumes 30)"; continue; }
  dec() { ffmpeg -v error -i "$mp4" -vf "select='not(mod(n\,3))',scale=854:480" -vsync 0 -pix_fmt rgb24 -f rawvideo -; }
  h1=$(dec | sha256sum | cut -c1-16)
  dec | build/cv-replay $ARGS --model models/clearview_reader.onnx > $O/$id.host.jsonl 2>/dev/null
  dec | "$ROOT/tools/qemu/vm/theatre-ssh.sh" ". /data/clearview/bin/cv-env.sh; cd /data/clearview; cv-replay $ARGS --model share/clearview_reader.onnx 2>/dev/null" > $O/$id.qnx.jsonl
  h2=$(dec | sha256sum | cut -c1-16)
  echo "$id input sha256 $h1 $h2 host $(wc -l < $O/$id.host.jsonl) qnx $(wc -l < $O/$id.qnx.jsonl)"
done
python3 -I tools/qemu/parity_report.py $O > $O/summary.json
cat $O/summary.json | head -30
