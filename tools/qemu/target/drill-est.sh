#!/bin/sh
# Fault drill from "established": like drill.sh, but every fault waits (up to 60 s) for
# /dev/clearview/status to read mode=clear first and logs the state it found.
# Fault drill on the QNX target, pipeline started by cv-start.sh (run as root).
#   drill.sh <out dir> [rounds]
# Writes state.jsonl (cv-state --follow: every published gate state, with the
# monitor's "offline" rule applied) and events.txt ("<monotonic ns> <event>").
# Faults are real ones where the OS allows: the camera service frozen (SIGSTOP),
# the reader crashed (SIGSEGV), hung (SIGSTOP), the gate hung (SIGSTOP) and killed.
# The analysis (tools/qemu/drill_report.py) checks that the gate never shows
# "established" while impaired and times each response.
O=${1:?out}; N=${2:-3}
B=/data/clearview/bin; . $B/cv-env.sh
mkdir -p "$O"; : > "$O/events.txt"
ev() { echo "$($B/cv-state --now) $*" >> "$O/events.txt"; }
wc_() { k=0; while [ $k -lt 600 ]; do grep -q "mode=clear" /dev/clearview/status 2>/dev/null && { ev "at-onset clear"; return; }; sleep 0.1; k=$((k+1)); done; ev "at-onset not-clear"; }
pidof_() { pidin -F '%a %N' | awk -v n="$1" '$2==n {print $1; exit}'; }
$B/cv-state --follow > "$O/state.jsonl" 2>/dev/null &
FOL=$!
sleep 8; ev start
i=0
while [ $i -lt $N ]; do
  i=$((i+1))
  wc_
  ev "camera-stall-begin $i"; slay -s SIGSTOP -f sensor; sleep 4
  slay -s SIGCONT -f sensor; ev "camera-stall-end $i"; sleep 8
  wc_
  ev "frozen-begin $i"; slay -s SIGUSR2 -f cv-scope; sleep 6
  slay -s SIGUSR2 -f cv-scope; ev "frozen-end $i"; sleep 8
  wc_
  ev "reader-slow-begin $i"; slay -s SIGUSR1 -f cv-reader; sleep 4
  slay -s SIGUSR1 -f cv-reader; ev "reader-slow-end $i"; sleep 8
  wc_
  p=$(pidof_ cv-reader); ev "reader-crash $i pid=$p"; kill -s SEGV $p; sleep 12
  wc_
  p=$(pidof_ cv-reader); ev "reader-hang $i pid=$p"; kill -s STOP $p; sleep 8
  ev "reader-hang-check $i newpid=$(pidof_ cv-reader)"; kill -s CONT $p 2>/dev/null; sleep 8
  wc_
  p=$(pidof_ cv-gate); ev "gate-hang $i pid=$p"; kill -s STOP $p; sleep 8
  ev "gate-hang-check $i newpid=$(pidof_ cv-gate)"; kill -s CONT $p 2>/dev/null; sleep 10
  wc_
  p=$(pidof_ cv-gate); ev "gate-kill $i pid=$p"; kill -s KILL $p; sleep 12
done
ev end
kill $FOL
pidin -F '%a %b %N %p %U' | grep -E ' (cv-[a-z]+|ham) ' > "$O/pidin-after.txt"
cp /data/clearview/runs/ham.log "$O/ham.log" 2>/dev/null
slog2info | grep -E 'cv_|slm' > "$O/slog2.txt"
echo "drill done: $(wc -l < "$O/state.jsonl") states, $(wc -l < "$O/events.txt") events"
