#!/bin/sh
# Outage-relatch check on the target (root, pipeline up via cv-start.sh): each round waits
# until the gate says "established" (mode=clear), freezes the camera service for <stall> s
# (SIGSTOP sensor), resumes it, and logs events. tools/qemu/relatch_report.py then measures
# how long after the picture came back the gate first says "established" again.
#   relatch.sh <out dir> [rounds=3] [outage s=1] [stall|frozen]
# frozen: cv-scope repeats its last frame (SIGUSR2 toggles), so readings keep arriving.
O=${1:?out}; N=${2:-3}; ST=${3:-1}; K=${4:-stall}
B=/data/clearview/bin; . $B/cv-env.sh
mkdir -p "$O"; : > "$O/events.txt"
ev() { echo "$($B/cv-state --now) $*" >> "$O/events.txt"; }
$B/cv-state --follow > "$O/state.jsonl" 2>/dev/null &
FOL=$!
i=0; w=0
while [ $i -lt $N ] && [ $w -lt 1500 ]; do
  if grep -q '^mode=clear' /dev/clearview/status; then
    i=$((i+1)); ev "$K-begin $i"
    if [ $K = frozen ]; then slay -s SIGUSR2 -f cv-scope; sleep $ST; slay -s SIGUSR2 -f cv-scope
    else slay -s SIGSTOP -f sensor; sleep $ST; slay -s SIGCONT -f sensor; fi
    ev "$K-end $i"; sleep 12
  else
    sleep 0.2; w=$((w+1))
  fi
done
ev end
kill $FOL
echo "relatch done: $i rounds, $(wc -l < "$O/state.jsonl") states"
