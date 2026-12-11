# Building and running clearview

Runs on the free non-commercial QNX Everywhere SDP 8.0, developed against the SDP's own x86_64 QEMU disk image
(booted under KVM) and Raspberry Pi 5 (aarch64le). Toolchain: `qcc`/`q++` (GCC 12.2 in SDP 8.0), CMake 3.16+.
Libraries on target, from the QNX open-source apk repository: `onnxruntime` 1.24.4 (8.0.5/extra),
`sdl3` + `sdl2-compat` (8.0.3/extra), `qnx-sf-camapi` (Sensor Framework). The host build uses ONNX Runtime
1.24.4 too, so the model runs on the same runtime version on both.

## Status

| Part | Linux host | QNX 8.0 |
|---|---|---|
| Portable core (gate, quality, frame ring, ORT reader) | built, unit tests pass | built x86_64 + aarch64le, 0 warnings (`measurements/qnx/qnx-build/`) |
| QNX layer (`src/os/qnx/`, camapi source) | n/a | runs in the SDP 8.0 x86_64 disk image under QEMU |
| slm / HAM | n/a | QEMU: `config/qnx/qemu/clearview-qemu.slm.xml`, HAM from the SDP, run |
| secpol | n/a | pushed by the boot hook before any clearview process starts, enforced (`boot-clearview.sh`, `load-policy.sh`, `measurements/qnx/qemu/secpol/`, `r9-demo`) |
| Latency | `eval/e2e_host.json` | QEMU tracelogger: `measurements/qnx/qemu/trace/` (README) |
| Raspberry Pi 5 | n/a | not run |

## 1. Host (Linux) build and tests

Needs: g++ 11+, CMake, OpenCV 4 dev (videoio/imgproc, for the host video source and `cv-replay`), SDL2 dev,
Python 3 with numpy (for the e2e test and latency report).

```sh
mkdir -p third_party && cd third_party
curl -LO https://github.com/microsoft/onnxruntime/releases/download/v1.24.4/onnxruntime-linux-x64-1.24.4.tgz
tar xzf onnxruntime-linux-x64-1.24.4.tgz && cd ..
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j4
(cd build && ctest --output-on-failure)       # unit + e2e_host (e2e is "Skipped" without the demo clip)
```

Run the whole pipeline on a recorded clip (host stand-in for slm and HAM):

```sh
build/cv-launch --video /path/to/clip.mp4 --model models/clearview_reader.onnx
# faults, as in the demo:
pkill -USR1 -x cv-scope    # picture lost (toggle)
pkill -USR1 -x cv-reader   # reader 400 ms slow per frame (toggle)
pkill -USR2 -x cv-reader   # reader crashes; cv-launch restarts it and tells the gate
build/cv-state --follow    # gate state as JSON lines
```

Host sockets live in `$CLEARVIEW_RUN` (default `/tmp/clearview-<uid>`); set `CLEARVIEW_TRACE=file.csv` to
record the trace points, then `python3 tools/latency/frame_timing_report.py file.csv`.

## 2. Model

The trained graph is `models/clearview_reader.onnx` (input `frames` [1,3,192,320] float, ImageNet
normalised; output `probs` [1,5] = two structures, triangle, plate, clip applier, scissors). To rebuild it:

```sh
python3 -m venv --system-site-packages .venv && . .venv/bin/activate   # torch with CUDA already installed
pip install torchvision onnx onnxruntime pillow numpy huggingface_hub
python3 -I tools/data/fetch_endoscapes.py       # 11,090 labelled frames by HTTP range (~1.1 GB)
python3 tools/data/fetch_sages.py test           # rated frames only, ffmpeg seeks over HTTP
python3 tools/data/fetch_sages.py train
python3 -I tools/data/fetch_cholec80.py          # 15 videos, tool labels, deleted after frame extraction
python tools/train/build_index.py
python tools/train/train.py --epochs 14
python tools/train/score_heldout.py models/clearview_reader.onnx --out eval/results.json
```

## 3. QNX build and the QEMU target (what was actually run)

From a fresh clone (verified 2026-11-14: clone, configure, build x86_64, 0 warnings, ELF interp
`/usr/lib/ldqnx-64.so.2`). The sysroot tooling is vendored in `tools/libroot/` (see its README):
```sh
git clone <repo> clearview && cd clearview
source ~/qnx800/qnxsdp-env.sh
python3 -I tools/libroot/apk_libroot.py x86_64     # once per arch: builds ~/qnx-sysroot-x86_64 from repo.oss.qnx.com
python3 -I tools/libroot/apk_libroot.py aarch64le  # only for the Pi 5 build
cmake -S . -B build-qnx-x86_64 -DCMAKE_TOOLCHAIN_FILE=cmake/nto-x86_64.toolchain.cmake && cmake --build build-qnx-x86_64 -j2
cmake -S . -B build-qnx-aarch64le -DCMAKE_TOOLCHAIN_FILE=cmake/nto-aarch64le.toolchain.cmake && cmake --build build-qnx-aarch64le -j2
secpolcompile -o /tmp/cv.bin config/qnx/clearview.secpol   # syntax check of the product policy alone
```

The policy actually pushed on the QEMU target is `secpol-qsti.bin`: the product policy merged (`-m`) with the
QSTI additions (`config/qnx/qemu/guest-additions.secpol`: `default` type, `cv_slm_t`, and `ham_t` for HAM).
`tools/qemu/install-on-guest.sh` builds and ships it on every run; by hand it is:
```sh
source ~/qnx800/qnxsdp-env.sh
secpolcompile -m -o build-qnx-x86_64/secpol-qsti.bin config/qnx/clearview.secpol config/qnx/qemu/guest-additions.secpol
# shipped to /data/clearview/share/secpol-qsti.bin; on the target, as root:
/data/clearview/bin/load-policy.sh     # ln -sPf .../secpol-qsti.bin /proc/boot/secpol.bin && secpolpush
CV_TYPED=1 CV_PRIO_ABLE=1 /data/clearview/bin/cv-start.sh 2   # HAM as ham_t, slm as cv_slm_t, components typed
# With CV_TYPED=1 slm also starts `cv-ham --broker 26` (cv_ham_t, 1104:521); the reader runs with --hb-broker and
# beats the broker, never HAM (cv_reader_t has no ham_t connect). Last, as root on the target:
#   /data/clearview/bin/seal-image.sh   # empties sudo/abuild, disables EVERY NOPASSWD rule in /etc/sudoers.d
#                                          # (incl. qnxuser's shutdown/reboot), locks root's password
# It also locks root's password, allows root by SSH key only, and adds a boot hook to post_startup.sh (before its
# `exit 0`) running bin/boot-clearview.sh: sensor conf, secpol push, CV_TYPED=1 cv-start.sh. So a reboot comes back
# policed. Root afterwards: `ssh -i <key> -p $CV_PORT root@127.0.0.1 (or tools/qemu/vm/theatre-root.sh)` (key in /root/.ssh/authorized_keys before lockdown).
# The script ends by sending sshd SIGHUP (it re-reads PermitRootLogin), so root by key works straight away: measured
# on a 1 GB / 2 vCPU VM, lockdown then a new root login, then `shutdown -S reboot` as root, back policed in ~12 s
# (measurements/qnx/qemu/r8-lockdown-sshd/log.txt). Install the root key BEFORE lockdown: the stock image's
# /data/home/root/.ssh/authorized_keys is empty, and after lockdown nothing else can write it.
# The boot hook also replaces the image's own sensor service: post_startup.sh starts it with sensor_qemu.conf (unit 2 =
# colour bars) before the hook, only one instance may run, and the bars read as "Lens fogged or blurred" forever.
```
The probes are built by install-on-guest.sh too: `qcc -Vgcc_ntox86_64 -O2 -o build-qnx-x86_64/cv-probe tools/qemu/cv_probe.c -lsocket`
and `qcc -Vgcc_ntox86_64 -O2 -o build-qnx-x86_64/cv-hamprobe tools/qemu/cv_hamprobe.c -lham`.
Every binary links ONNX Runtime. Its C++ therefore goes through the Linux clang++, built on the apk's libc++ headers (ABI v1), and qcc
does the final link (`cmake/nto-shared.cmake`, using `tools/libroot/cmake/clang-libcxx.cmake`). Sysroot: `~/qnx-sysroot-<arch>`.

QEMU: the SDP's x86_64 disk image booted headless from a qcow2 overlay (`tools/qemu/vm/theatre-boot.sh`; VM dir `CV_VM`, SSH port `CV_PORT`, default 6022; 1 GB / 2 vCPU; `CV_VNC=46` shows the guest display on VNC). New VM: `tools/qemu/vm/unpack_theatre_image.py`, `new-overlay.sh`, then `install-key.py <vm>/serial.sock <key>.pub --root` (logs in on the serial console as the stock qnxuser).
1. `source ~/qnx800/qnxsdp-env.sh; tools/qemu/install-on-guest.sh` (binaries, the apk libraries the image lacks, model, HAM,
   libham, `secpol-qsti.bin`, both SLM XMLs, `sensor-clearview.conf`, cv-probe, cv-hamprobe to `/data/clearview`).
   Self-contained: it lists the target's libraries over SSH and walks DT_NEEDED with the vendored
   `tools/libroot/runtime_libs.py`; nothing outside the repo except the SDK, the apk sysroot and the VM dir (SSH through `tools/qemu/vm/theatre-ssh.sh`, `theatre-root.sh`).
   Verified from a fresh clone 2026-11-15.
2. Clips: `tools/qemu/make_clip.sh <mp4> <mov> 90` (BGRA, 1024x576, 10 fps), copy to `/data/share/sensor/`
   owned 521:521, then as root `sensor -U 521:521 -r /data/share/sensor -c /data/clearview/share/sensor-clearview.conf`
   (`config/qnx/qemu/sensor-clearview.conf`: unit 2 SAGES e60de21a, unit 3 Cholec80 video 39).
3. As root: `/data/clearview/bin/cv-start.sh 2`; `cat /dev/clearview/status`; `cv-stop.sh` to stop.
4. Checks: `tools/qemu/parity.sh`, `bin/drill.sh <dir> 3` (or `bin/drill-est.sh <dir> 1`: every fault from `mode=clear`) then `tools/qemu/drill_report.py`,
   `bin/trace.sh <kev> 15 [4 9]` then `traceprinter -f <kev> | tools/qemu/trace_report.py`, `bin/attack.sh`.

   Last step before a demo: put your key in `/data/home/root/.ssh/authorized_keys`, then as root `bin/seal-image.sh`
   (removes qnxuser's passwordless root; after it `sudo -n id` fails and root by key works without a reboot).
   VM size: 1 GB / 2 vCPU is enough. Measured after reboot: SAGES clip at 10.0 fps, late=0, `mode=clear` 3 s after
   root SSH answered (measurements/qnx/qemu/r8-sensor-boot, r8-lockdown-sshd). The review's "never clear" on that size was the
   sensor race above, not memory or CPU (FreeMem 497 MB of 1023 MB, hogs near idle).
5. Priority cap: `source ~/qnx800/qnxsdp-env.sh; tools/qemu/mkifs-cap.sh <workdir> 20` rebuilds the disk image's
   IFS with procnto `-P 20` (users get 1-19, below io-sock at 21; symlinks kept) and starts the image's `random`
   as root (stock `random -U 22:22` drops root and then cannot create its seed thread under a cap, and io-sock
   dies with it). Boot with `CV_IFS=<workdir>/ifs-cap20.bin tools/qemu/vm/theatre-boot.sh`, start the sensor service, then
   `CV_PRIO_ABLE=1 bin/cv-start.sh 2` (gate 40f and scope 30f get the priority ability) and
   `bin/attack.sh <dir> 4 19 15` (cap-1) and `bin/attack.sh <dir> 4 63 20`. To watch the gate while SSH is starved,
   first run `on -p 70f bin/cv-state --follow > /dev/ser1 &` (states land in the serial log). `-P 10` is not
   usable: users then cannot run at the default priority 10 and sshd's fork fails (measurements/qnx/qemu/cap10-privrandom).
6. Outage re-latch: `tools/eval/outage_relatch.py make <readings.jsonl> 8.0 <dir>`, then
   `bin/cv-replay --readings <dir>/frozen.jsonl` on the target and `outage_relatch.py score <out> 8.0 11.0`.
