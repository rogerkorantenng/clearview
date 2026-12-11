#!/bin/sh
# Re-runs the HAM-broker confused-deputy attack (run as root, typed stack up):
#   1. a root-owned `sleep 600` is the victim;
#   2. the real reader is SIGSTOPped (so it stops beating);
#   3. a process in cv_reader_t (uid 1102) sends the broker one beat naming the victim's pid;
#   4. 7 s later: is the victim alive, and was the hung reader killed and replaced?
# Pass = victim alive AND the reader replaced by a new pid.
#   deputy-check.sh <out file>
O=${1:?out}
B=/data/clearview/bin; . $B/cv-env.sh
pidof_() { pidin -F '%a %N' | awk -v n="$1" '$2 ~ n"$" {print $1; exit}'; }
{
date
sleep 600 &
V=$!
R=$(pidof_ cv-reader)
echo "victim (root sleep) pid $V; reader pid $R"
kill -STOP $R
on -T cv_reader_t -u 1102:521 $B/cv-beatspoof $V 1
sleep 7
if kill -0 $V 2>/dev/null; then echo "victim: ALIVE"; vic=ok; else echo "victim: KILLED"; vic=bad; fi
N=$(pidof_ cv-reader)
if [ -n "$N" ] && [ "$N" != "$R" ]; then echo "reader: hung pid $R replaced by $N"; rd=ok
else echo "reader: still pid $R (not killed)"; rd=bad; kill -CONT $R; fi
kill $V 2>/dev/null
tail -5 /data/clearview/runs/cv-ham.out 2>/dev/null
slog2info 2>/dev/null | grep -E 'cv-ham|beat' | tail -6
[ $vic = ok ] && [ $rd = ok ] && echo "RESULT: PASS" || echo "RESULT: FAIL"
} > "$O" 2>&1
cat "$O"
