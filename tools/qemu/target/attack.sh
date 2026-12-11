#!/bin/sh
# The unprivileged priority attack (run as root, pipeline up via cv-start.sh):
# uid 1000 (qnxuser, no abilities) starts <threads> spinners at SCHED_FIFO <prio> for
# <secs> s. An observer at FIFO 70 (root) follows the gate state the whole time: the
# gate's resource manager thread inherits the observer's priority while it replies, so
# a starved gate shows up as a state that stops moving ("offline"), not as silence.
#   attack.sh <out dir> [threads] [prio] [secs]
O=${1:?out}; N=${2:-4}; P=${3:-63}; D=${4:-20}
B=/data/clearview/bin; . $B/cv-env.sh
mkdir -p "$O"; : > "$O/events.txt"
ev() { echo "$($B/cv-state --now) $*" >> "$O/events.txt"; }
on -p 70f $B/cv-state --follow > "$O/state.jsonl" 2>/dev/null &
FOL=$!
sleep 6
pidin -F '%a %b %N %p %U' | grep -E ' (cv-[a-z]+|ham|sensor) ' > "$O/pidin-before.txt"
ev "attack-begin uid1000 threads=$N prio=$P secs=$D"
on -u 1000:1000 $B/cv-spin $N $P $D > "$O/spin.txt" 2>&1
ev "attack-end"
sleep 10
ev end
kill $FOL
pidin -F '%a %b %N %p %U' | grep -E ' (cv-[a-z]+|ham|sensor) ' > "$O/pidin-after.txt"
grep -a -E 'cv-|clearview' /data/clearview/runs/ham.log | tail -20 > "$O/ham-tail.txt"
slog2info | grep -E 'cv_|slm' | tail -60 > "$O/slog2.txt"
echo "attack done: $(wc -l < "$O/state.jsonl") states"
