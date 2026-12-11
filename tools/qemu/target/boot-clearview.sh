#!/bin/sh
# Boot hook (run as root from /etc/startup/post_startup.sh, installed by seal-image.sh):
# the quick-start image boots with no policy, so push clearview's policy and start the typed stack
# on every boot. Without it a reboot would bring the system back unpoliced.
cd /data/clearview || exit 1
exec > runs/boot-hook.out 2>&1
set -x
date
. bin/cv-env.sh
mkdir -p /data/share/sensor
# post_startup.sh starts the stock sensor service (sensor_qemu.conf, unit 2 = colour-bar
# simulator_camera.mov) before this hook runs, and only one instance may run: ours then fails
# and the reader sees colour bars, which the view check rightly calls "Lens fogged or blurred"
# forever (seen on every boot). Replace a sensor that is not running our config.
CONF=/data/clearview/share/sensor-clearview.conf
if pidin -p sensor arg 2>/dev/null | grep -q sensor_qemu.conf; then
    slay -f sensor
    i=0; while [ -e /dev/sensor ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done
fi
pidin -p sensor arg 2>/dev/null | grep -q "$CONF" || sensor -U 521:521 -r /data/share/sensor -c $CONF
waitfor /dev/sensor/camera${CV_UNIT:-2} 10 >/dev/null 2>&1
pidin -p sensor arg | grep -q "$CONF" || echo "boot-clearview: sensor is NOT running $CONF"
bin/load-policy.sh || exit 1
CV_TYPED=1 CV_PRIO_ABLE=1 bin/cv-start.sh ${CV_UNIT:-2}
[ -e /dev/screen ] && bin/monitor-start.sh
