Colour check, camera path on QEMU (2026-11-14). Clip: tools/qemu/make_clip.sh -> ffmpeg -pix_fmt bgra,
fourcc patched to "raw ". cv-snap dumped the newest frame from the shared ring (frame 1643, unit 2,
SAGES e60de21a) while the pipeline ran. Matched against every 10 fps frame of the original mp4
(same scaling path: 1024x576 bicubic, then nearest to 854x480):
  ring mean RGB          76.3 48.1 44.2
  best source frame 581  75.0 48.4 43.1
  mean abs diff vs source 2.01, vs the source with R and B swapped 22.14
So frames reach the ring in the original colours. ring-unit2-e60de21a.png, source-frame-581.png.
The host/QNX parity (measurements/qnx/qemu/parity) does not go through the camera: both sides read the same
RGB24 bytes decoded from the original mp4.
