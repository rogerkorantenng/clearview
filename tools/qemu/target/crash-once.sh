#!/bin/sh
# One reader crash from mode=clear (as root): times the gate's drop with the policy and typed HAM.
#   crash-once.sh <out dir> [tries]
O=${1:?out}; N=${2:-3}
B=/data/clearview/bin; . $B/cv-env.sh
mkdir -p "$O"; : > "$O/events.txt"
ev() { echo "$($B/cv-state --now) $*" >> "$O/events.txt"; }
pidof_() { pidin -F '%a %N' | awk -v n="$1" '$2==n {print $1; exit}'; }
$B/cv-state --follow > "$O/state.jsonl" 2>/dev/null &
FOL=$!
i=0
while [ $i -lt $N ]; do
  i=$((i+1)); k=0
  while [ $k -lt 900 ]; do grep -q "mode=clear" /dev/clearview/status 2>/dev/null && break; sleep 0.1; k=$((k+1)); done
  grep -q "mode=clear" /dev/clearview/status && ev "at-onset clear" || ev "at-onset not-clear"
  p=$(pidof_ cv-reader); ev "reader-crash $i pid=$p"; kill -s SEGV $p; sleep 6
done
kill $FOL
pidin -f a_n | grep -E 'ham|cv-' > "$O/pidin-types.txt"
echo "done: $(wc -l < "$O/state.jsonl") states"
