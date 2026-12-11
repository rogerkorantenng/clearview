#!/bin/sh
# Boot the QNX 8.0 quick-start image headless (KVM, user-mode networking, no sudo).
#   CV_IFS=<ifs-cap20.bin> tools/qemu/vm/theatre-boot.sh
# CV_RES (e.g. 1920x1080: guest display size) CV_MEM (1G) CV_SMP (2) CV_OVERLAY (overlay.qcow2) CV_VNC (unset: no VNC; N: VNC on 127.0.0.1:N,
# shows the guest's QNX Screen display). Serial console: $CV_VM/serial.sock (log serial.log);
# QEMU monitor: $CV_VM/monitor.sock. Stop: kill $(cat $CV_VM/qemu.pid)
. "$(dirname "$0")/theatre-env.sh"
Q=$CV_VM/qsti/qemu/output
mac=$(grep ^OPT_MACADDR "$Q/options" | cut -d"'" -f2)
cd "$CV_VM" || exit 1
if [ -f qemu.pid ] && kill -0 "$(cat qemu.pid)" 2>/dev/null; then echo "already running (pid $(cat qemu.pid))"; exit 1; fi
GPU=""; [ -n "$CV_RES" ] && GPU=",xres=${CV_RES%x*},yres=${CV_RES#*x}"
VNC=""; [ -n "$CV_VNC" ] && VNC="-vnc 127.0.0.1:$CV_VNC"
: > serial.log
nohup qemu-system-x86_64 -pidfile qemu.pid -nographic \
 -chardev socket,id=ser0,path=serial.sock,server=on,wait=off,logfile=serial.log -serial chardev:ser0 \
 -monitor unix:monitor.sock,server,nowait \
 -m "${CV_MEM:-1G}" -smp "${CV_SMP:-2}" --enable-kvm --cpu host -drive file="${CV_OVERLAY:-overlay.qcow2}",if=ide,id=drv0 \
 -netdev user,id=net0,hostfwd=tcp:127.0.0.1:$CV_PORT-:22 -device virtio-net-pci,netdev=net0,mac=$mac \
 -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 \
 -vga none -device virtio-vga-gl$GPU -display egl-headless $VNC \
 -kernel "${CV_IFS:-$Q/ifs.bin}" > qemu.out 2>&1 &
i=0; while [ $i -lt 180 ]; do grep -aq "login:" serial.log 2>/dev/null && break; sleep 1; i=$((i+1)); done
echo "started (pid $(cat qemu.pid 2>/dev/null)), ssh port $CV_PORT${CV_VNC:+, vnc :$CV_VNC}"
