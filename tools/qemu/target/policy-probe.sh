#!/bin/sh
# Run as root after load-policy.sh and `CV_TYPED=1 CV_PRIO_ABLE=1 cv-start.sh 2`.
# Shows the types the pipeline runs in, what the pushed policy refuses, and that the gate still works.
B=/data/clearview/bin
t() { echo "\$ $*"; "$@" 2>&1; echo "  -> exit $?"; }
echo '== types (pidin -f a_n) and uids (pidin -F)'; pidin -f a_n | grep -E 'cv-|slm'; pidin -F '%a %N %U %I' | grep -E ' (cv-[a-z]+|slm) '
echo "== /dev/clearview/status from each type"
t cat /dev/clearview/status
t on -T cv_monitor_t -u 1000:1000 cat /dev/clearview/status
t on -T cv_voice_t -u 1000:1000 cat /dev/clearview/status
t on -T cv_scope_t -u 1000:1000 cat /dev/clearview/status
t on -T cv_ham_t -u 1000:1000 cat /dev/clearview/status
echo "== priority: uid 1000 asking for FIFO 63, and for the level its type allows"
t on -T cv_scope_t -u 1000:1000 -p 63f /bin/echo ran-at-63
t on -T cv_monitor_t -u 1000:1000 -p 63f /bin/echo ran-at-63
t on -T cv_scope_t -u 1000:1000 -p 30f /bin/echo ran-at-30
t on -u 1000:1000 -p 63f /bin/echo untyped-ran-at-63
echo "== gate still working (5 reads, 1 s apart)"
for i in 1 2 3 4 5; do cat /dev/clearview/status; sleep 1; done
