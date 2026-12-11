#!/bin/sh
# Start the OR monitor (cv-monitor, SDL2 on QNX Screen) full screen on the quick-start image's display.
# Runs in its own secpol type (cv_monitor_t: connect to the gate's /dev/clearview/state and to Screen,
# nothing else) at 8r, below every pipeline thread (reader 25f, scope 30f, voice 35f, gate 40f), so a slow or
# stuck display can never delay a reading. Its own uid, 1105, with the image's `screen` group (36, which
# Screen admits) and `sensor` (521, the services' group: it reads cv-scope's endpoint in /var/run/clearview and asks it for a ring handle), and no root.
B=/data/clearview/bin; S=/data/clearview/share
. $B/cv-env.sh
slay -f cv-monitor 2>/dev/null
waitfor /dev/screen 10 >/dev/null 2>&1
on -p 8r -T cv_monitor_t -u 1105:36,521 $B/cv-monitor --fullscreen --fonts $S/fonts </dev/null >/data/clearview/runs/monitor.out 2>&1 &
