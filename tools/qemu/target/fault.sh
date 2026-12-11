#!/bin/sh
# One fault at a time, for a recorded demo (run as root). Same faults and event names as
# drill-est.sh, so tools/qemu/drill_report.py scores the run: events go to $CV_DEMO/events.txt
# ("<monotonic ns> <event>"), and `fault.sh follow` keeps cv-state --follow in $CV_DEMO/state.jsonl.
#   fault.sh follow | wait-clear | stall | frozen | slow | crash | hang | gate-kill | stop-follow
B=/data/clearview/bin; . $B/cv-env.sh
O=${CV_DEMO:-/data/clearview/runs/demo}; mkdir -p "$O"
ev() { echo "$($B/cv-state --now) $*" >> "$O/events.txt"; }
pidof_() { pidin -F '%a %N' | awk -v n="$1" '$2==n {print $1; exit}'; }
st() { sed -e 's/ intent=.*//' /dev/clearview/status; }
newpid() {  # wait up to 10 s for a new pid of $1 (old $2); print it and the time taken
  k=0; while [ $k -lt 100 ]; do n=$(pidof_ "$1"); [ -n "$n" ] && [ "$n" != "$2" ] && break; sleep 0.1; k=$((k+1)); done
  echo "$1: new pid $n (polled ${k}00 ms)"; }
case "$1" in
follow) : > "$O/events.txt"; $B/cv-state --follow > "$O/state.jsonl" 2>/dev/null & echo $! > "$O/follow.pid"; ev start; echo "state log: $O/state.jsonl" ;;
stop-follow) ev end; kill "$(cat "$O/follow.pid")" ;;
wait-clear) k=0; while [ $k -lt 900 ]; do grep -q "mode=clear" /dev/clearview/status && break; sleep 0.1; k=$((k+1)); done
   if grep -q "mode=clear" /dev/clearview/status; then ev "at-onset clear"; else ev "at-onset not-clear"; fi; st ;;
stall) ev "camera-stall-begin 1"; slay -s SIGSTOP -f sensor; echo "camera service: SIGSTOP"; sleep 0.6; st; sleep 3.4
   slay -s SIGCONT -f sensor; ev "camera-stall-end 1"; echo "camera service: SIGCONT" ;;
frozen) ev "frozen-begin 1"; slay -s SIGUSR2 -f cv-scope; echo "cv-scope: re-sending the same frame"; sleep 0.8; st; sleep 5.2
   slay -s SIGUSR2 -f cv-scope; ev "frozen-end 1"; echo "cv-scope: live frames again" ;;
slow) ev "reader-slow-begin 1"; slay -s SIGUSR1 -f cv-reader; echo "cv-reader: +400 ms per frame"; sleep 0.6; st; sleep 3.4
   slay -s SIGUSR1 -f cv-reader; ev "reader-slow-end 1"; echo "cv-reader: normal speed" ;;
crash) p=$(pidof_ cv-reader); ev "reader-crash 1 pid=$p"; kill -s SEGV $p; echo "cv-reader pid $p: SIGSEGV"; sleep 0.5; st; newpid cv-reader $p ;;
hang) p=$(pidof_ cv-reader); ev "reader-hang 1 pid=$p"; kill -s STOP $p; echo "cv-reader pid $p: SIGSTOP (hung, still alive)"; sleep 0.5; st
   newpid cv-reader $p; ev "reader-hang-check 1 newpid=$(pidof_ cv-reader)"; kill -s CONT $p 2>/dev/null ;;
gate-kill) p=$(pidof_ cv-gate); ev "gate-kill 1 pid=$p"; kill -s KILL $p; echo "cv-gate pid $p: SIGKILL"; newpid cv-gate $p ;;
*) echo "usage: fault.sh follow|wait-clear|stall|frozen|slow|crash|hang|gate-kill|stop-follow"; exit 2 ;;
esac
