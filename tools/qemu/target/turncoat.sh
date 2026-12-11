#!/bin/sh
# The hostile-reader suite (run as root, typed stack up). cv-turncoat runs twice:
#   typed     in the reader's own type, uid and group, as slm starts cv-reader
#   control   same uid and group, no type: shows which refusals the type adds
# The gate's status and the stack's pids are taken before and after, so the
# file also shows that the real reader and the gate never noticed.
#   turncoat.sh <out dir> [camera unit, default 2]
O=${1:?out dir}; U=${2:-2}
B=/data/clearview/bin; . $B/cv-env.sh
mkdir -p "$O"
stack() { pidin -F '%a %N %U' | grep -E ' cv-(gate|scope|reader|ham|voice|monitor) ' | sort -u; }
{ date; cat /dev/clearview/status; stack; } > "$O/before.txt" 2>&1
echo "\$ on -T cv_reader_t -u 1102:521 cv-turncoat --camera-unit $U" > "$O/typed.txt"
on -T cv_reader_t -u 1102:521 $B/cv-turncoat --camera-unit $U >> "$O/typed.txt" 2>&1
echo "exit $?" >> "$O/typed.txt"
echo "\$ on -u 1102:521 cv-turncoat --camera-unit $U   (no type)" > "$O/control.txt"
on -u 1102:521 $B/cv-turncoat --camera-unit $U >> "$O/control.txt" 2>&1
echo "exit $?" >> "$O/control.txt"
sleep 2
{ date; cat /dev/clearview/status; stack; slog2info 2>/dev/null | grep -E 'rejected a reading|refused a beat' | tail -4; } > "$O/after.txt" 2>&1
grep -E '^(REFUSED|ALLOWED|CONTAINED)|^# [0-9]' "$O/typed.txt"
tail -1 "$O/typed.txt"
cat "$O/after.txt"
