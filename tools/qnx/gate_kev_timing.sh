#!/bin/sh
# Run on the QNX target (as root: tracelogger needs the trace ability) while the
# pipeline is up. Logs 20 s of kernel events plus our user events
# (_NTO_TRACE_USER: frame in, read start/done, gate decision, gate say, voice
# start, combined latency events) to a .kev for the System Profiler.
#   ./gate_kev_timing.sh /tmp/clearview.kev
# Then: traceprinter -f /tmp/clearview.kev > clearview.txt   (on target or host)
#       then read the user events (class _NTO_TRACE_USER, events 1-8 and 101-107)
#       in System Profiler; a traceprinter parser for tools/latency/ is TODO (needs a real .kev).
OUT=${1:-/tmp/clearview.kev}
tracelogger -w -s 20 -f "$OUT" -A SCENARIO=clearview-latency   # -w: wide mode keeps full user-event payloads
echo "wrote $OUT"
