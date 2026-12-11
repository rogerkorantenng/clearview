#!/bin/sh
# Stop clearview: its own slm instance first (by pid, never `slay slm`, which would also
# stop the image's system slm), then any component left over.
for p in $(pidin -F '%a %A' | grep '[s]lm -n /dev/slm-clearview' | awk '{print $1}'); do kill $p; done
sleep 1
slay -f cv-reader cv-scope cv-gate cv-voice cv-ham cv-state 2>/dev/null
sleep 1
true
