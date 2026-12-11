# cv-monitor on the guest's QNX Screen (2026-12-10, 1 GB / 2 vCPU, cap20 IFS, policy pushed)

cv-monitor started as `on -p 8r -T cv_monitor_t bin/cv-monitor --fullscreen --fonts share/fonts`
(below the reader at 10f), display 1920x1080 (virtio-vga-gl), grabbed over QEMU VNC.

- uncapped redraw (`uncapped-state.jsonl`, 95 s): camera fell to 6.3 fps; 101 "blind, no reading
  within 400 ms" episodes. Screen composition of an unthrottled redraw loop took the CPU the
  camera service and reader need (both at 10-11).
- `--max-fps 15` (new default, `capped15-state.jsonl`, 60 s): 10.0 fps, zero blind episodes.
