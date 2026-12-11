#!/bin/sh
# Start clearview on the QNX 8.0 quick-start image (as root). Run from anywhere.
#   cv-start.sh [camera unit]
# HAM first (if not running), then a private slm instance (/dev/slm-clearview) that starts
# and restarts cv-gate, cv-scope and cv-reader under their own uids (see the slm config).
# All three share gid 521 (the image's `sensor` group): the camera nodes are 0660 521:sensor,
# the endpoint directory is theirs, and HAM's heartbeat objects are made rw for its group
# (HAM runs as 0:521 with umask 007, -G 521), so non-root processes can beat to it.
# CV_PRIO_ABLE=1: also grant each component the priority ability up to its own level
# (needed once procnto -P caps unprivileged priorities, see tools/qemu/mkifs-cap.sh).
UNIT=${1:-2}
B=/data/clearview/bin; S=/data/clearview/share
. $B/cv-env.sh
$B/cv-stop.sh
# Endpoints ("pid chid") go in a root-owned run directory only the services' group can write
# (never world-writable /dev/shmem); the frame ring is anonymous and has no name at all.
R=/var/run/clearview
mkdir -p $R && chown 0:521 $R && chmod 1770 $R || exit 1
for f in gate reader scope hb; do rm -f $R/$f.ep $R/$f.ep.new; done
# cv-voice keeps a WAV of each line here (no sound card on the QEMU image).
mkdir -p /data/clearview/runs/voice && chown 1106:521 /data/clearview/runs/voice && chmod 750 /data/clearview/runs/voice
if [ -z "$(pidin -F '%N' | grep -E '(^|\/)ham *$')" ]; then   # %N is the path (data/clearview/bin/ham)
  # CV_TYPED=1: HAM runs in ham_t, so only the clearview types the policy grants can reach it.
  if [ "${CV_TYPED:-0}" = 1 ]; then ht="-T ham_t"; else ht=; fi
  (umask 007; on $ht -u 0:521 $B/ham -G 521 -t absolute -f /data/clearview/runs/ham.log </dev/null >/dev/null 2>&1 &)
  waitfor /proc/ham 5
fi
if [ "${CV_PRIO_ABLE:-0}" = 1 ]; then
  pg="-A priority,allow,nonroot:1-40"; ps="-A priority,allow,nonroot:1-30"; pv="-A priority,allow,nonroot:1-35"; pr="-A priority,allow,nonroot:1-25"
fi
# CV_TYPED=1 (after load-policy.sh pushed the policy): SLM in cv_slm_t starts every component in
# its own type (clearview-qemu-secpol.slm.xml).
sed -e "s/__UNIT__/$UNIT/" -e "s/__PRIOABLE_GATE__/$pg/" -e "s/__PRIOABLE_SCOPE__/$ps/" -e "s/__PRIOABLE_READER__/$pr/" -e "s/__PRIOABLE_VOICE__/$pv/" \
  $S/clearview-qemu.slm.xml > /tmp/clearview-slm.xml
if [ "${CV_TYPED:-0}" = 1 ]; then
  sed -e "s/__UNIT__/$UNIT/" $S/clearview-qemu-secpol.slm.xml > /tmp/clearview-slm.xml
  set -- on -T cv_slm_t
else set --; fi
"$@" slm -n /dev/slm-clearview -R 120/min -v /tmp/clearview-slm.xml </dev/null >/data/clearview/runs/slm.log 2>&1 &
waitfor /dev/clearview/state 10
waitfor $R/reader.ep 20
sleep 1
pidin -F '%a %b %N %p %U' | grep -E ' (cv-[a-z]+|ham|slm) ' | sort -n
