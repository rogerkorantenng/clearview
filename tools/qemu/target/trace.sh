#!/bin/sh
# Kernel trace of the running pipeline (root): tracelogger in wide mode for <secs> s,
# optionally with <threads> uid-1000 spinners at FIFO <prio> taking every CPU meanwhile.
#   trace.sh <out.kev> [secs] [threads prio]
# Analyse on the host: traceprinter -f out.kev | python3 -I tools/qemu/trace_report.py
OUT=${1:?out.kev}; S=${2:-30}; N=${3:-0}; P=${4:-9}
B=/data/clearview/bin; . $B/cv-env.sh
if [ "$N" -gt 0 ]; then on -u 1000:1000 $B/cv-spin $N $P $((S + 3)) > "$OUT.spin.txt" 2>&1 & sleep 1; fi
tracelogger -w -s "$S" -n 0 -f "$OUT" </dev/null > "$OUT.log" 2>&1
pidin -F '%a %b %N %p %U' | grep -E ' (cv-[a-z]+|ham|sensor) ' > "$OUT.pidin.txt"
cat /dev/clearview/status >> "$OUT.pidin.txt"
wait
ls -l "$OUT"
