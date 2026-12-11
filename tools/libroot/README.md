# QNX 8.0 apk sysroots (vendored copy for clearview; builds ~/qnx-sysroot-<arch>)

The SDP at `~/qnx800` (Build 141, qcc 12.2.0) has no camapi, OpenCV, ONNX Runtime or SDL2.
QNX publishes prebuilt QNX 8.0 binaries in a public, signed apk repository
(https://repo.oss.qnx.com). `apk_libroot.py` builds a cross-compile sysroot from it
without apk-tools:

| arch      | sysroot                  | packages | size  |
|-----------|--------------------------|----------|-------|
| x86_64    | `~/qnx-sysroot-x86_64`   | 227      | 608 MB |
| aarch64le | `~/qnx-sysroot-aarch64le`| 226      | 564 MB |

Download cache: `~/.cache/qnx-sysroot` (about 400 MB, both arches). The installed package
list with versions and repos is in `<sysroot>/PACKAGES.txt`.

## Regenerate

    python3 -I apk_libroot.py x86_64             # or aarch64le; --dry-run to only resolve
    python3 -I apk_libroot.py x86_64 --add sdl2-image-dev   # extra packages

Re-runs are idempotent: an unchanged package is skipped (about 8 s for a no-op run), a
changed one is replaced, and one that is no longer wanted is removed, using the per-file
record in `<sysroot>/.qnx-sysroot/installed.json`. If the sysroot dir has files but no
record, the script stops; move the dir aside first.

What gets verified:
- The signing key `qnxosd.rsa.pub` is pinned by SHA-256 in the script. It is published only
  on the repo host, so the pin is trust-on-first-use from 2026-11-13.
- Each `APKINDEX.tar.gz` RSA signature (via `openssl dgst -verify`) is checked.
- Each `.apk` is checked for its size, its control-segment SHA-1 against the signed index
  (`C:Q1...`), and its data-segment SHA-256 against `datahash` in `.PKGINFO`.
- Extraction runs in Python `tarfile`, with each member checked against the sysroot. Absolute
  paths, `..`, device nodes, hard links leaving the root and symlinks that resolve outside it
  (including through symlink chains) are rejected. Absolute in-package symlinks are rebased
  to relative ones, setuid bits are dropped, and `.pre/.post-install` scripts are ignored.
  Nothing from a package is ever executed.
- Downloads go to a fresh temp dir in the cache and are moved into place only after they
  pass the checks.

Repos used, in priority order: `8.0.5/{qnx-extra,extra,core}`, then `8.0.3/{qnx-extra,extra,core}`.
OpenCV, SDL and abseil exist only in 8.0.3/extra. ONNX Runtime, protobuf, ffmpeg and the Sensor
Framework exist only in 8.0.5. Both are QNX 8.0 ABI. `8.0.4/extra` has almost nothing, and
`8.0.0` returns 403.

## What's inside (same versions on both arches)

| Library | Package(s) | Headers | Libs | CMake / pkg-config |
|---|---|---|---|---|
| Camera API | `qnx-sf-camapi` 8.0.5-r0 (libs), `qnx-sf-base-dev` 8.0.5-r0 (headers) | `usr/include/camera/camera_api.h` (+ `camera_3a.h`, `camera_encoder.h`, ...) | `usr/lib/libcamapi.so.1`, `libcamapi_video.so.1` | none: use `qnx::camapi` from `cmake/apk-imported.cmake` |
| Sensor API | `qnx-sf-sensor-dev` 8.0.5-r0 | `usr/include/sensor/sensor_api.h` | `usr/lib/libsensor.so` | `qnx::sensor` |
| OpenCV | `opencv-dev` + `libopencv_*` 4.12.0-r1 (all 23 modules, incl. dnn, objdetect, videoio, imgcodecs, face, tracking) | `usr/include/opencv4/opencv2/` | `usr/lib/libopencv_*.so.412` | `usr/lib/cmake/opencv4/OpenCVConfig.cmake`, `opencv4.pc` |
| ONNX Runtime | `onnxruntime`, `onnxruntime-dev` 1.24.4-r0 (CPU EP) | `usr/include/onnxruntime/` | `usr/lib/libonnxruntime.so.1` | `usr/lib/cmake/onnxruntime/`, `libonnxruntime.pc` |
| SDL2 | `sdl2-compat`(-dev, -static) 2.32.60-r0 on `sdl3` 3.2.28-r4 | `usr/include/SDL2/`, `usr/include/SDL3/` | `libSDL2-2.0.so.0` (loads `libSDL3.so.0` with dlopen) | `usr/lib/cmake/SDL2/`, `SDL3/` |
| libc++ ABI v1 | `libc++`, `libc++-dev` 22.1.8_p0-r1, `liblocale-shim-dev`, `libunwind-dev` | `usr/include/c++/v1/`, `usr/include/shims/` | `libc++.so.1`, `libc++abi.so.1`, `libunwind.so.1`, `liblocale.a` | n/a |

The runtime dependencies are also installed: onetbb, ffmpeg 8.0, gstreamer 1.26.8, abseil, protobuf 31.1,
onnx 1.20.1, re2, flatbuffers, qnx-screen/egl/gles and others. Dependencies with no package in
any repo are listed at the bottom of `PACKAGES.txt`: `qnx-alsa`, `qnx-crypto`, `qnx-fd-notify`,
`qnx-io-sock`, `qnx-keyboard`, `qnx-libslog2`, `qnx-memstream`. They are base-OS pieces and are
not needed to link.

## Why two compilers

The apk C++ libraries are built against **LLVM libc++ 22 with ABI v1** (`libc++.so.1`, symbols
in `std::__1`). `q++` from SDP 8.0 (GCC 12) links QNX's own libc++, ABI v2 (`libc++.so.2`, `std::__2`).
So:

- **camapi and SDL2 (C APIs) work with plain `q++`.**
- **Do NOT use ONNX Runtime from a `q++` binary** (seen on QEMU, 2026-11-13).
  Env/SessionOptions work, but loading a real model SIGSEGVs: libonnxruntime throws
  `onnx::SchemaError` internally and the `q++` binary's `libc++.so.2` `__cxa_throw`/personality
  routine catches it (two C++ runtimes in one process). The linker warning
  `libc++.so.1, needed by libonnxruntime.so, may conflict with libc++.so.2` is real. **Build every
  ORT user with the clang route below**, like OpenCV users. clearview does (`cmake/nto-shared.cmake`).
- **The OpenCV C++ API does not link with `q++`.** `cv::imencode`, `cv::dnn::readNet` and similar
  take `std::string` or `std::vector` and resolve to `std::__1` symbols. GCC 12 also cannot use the
  libc++ 22 headers, which need GCC 15 or clang 20+.
- For OpenCV, compile C++ with **host `clang++-21`** (`/usr/bin/clang++-21`) as a generic-ELF
  compiler, using the apk's libc++ v1 headers and the macros qcc defines. Then **link with `qcc`**,
  which supplies the crt files, `ldqnx-64.so.2` and libc. clang 21 has no QNX driver
  (`*-nto-qnx8.0.0` is rejected), which is why it compiles only. Type sizes match qcc's on both
  arches. The only difference is that `wchar_t` is unsigned on QNX x86_64.
- Don't mix the two ABIs in one C++ interface. A project that uses OpenCV should build all of its
  C++ code with the clang route.

### Exact flags

`S=~/qnx-sysroot-<arch>`. Run `source ~/qnx800/qnxsdp-env.sh` first.

**q++ (camapi / SDL2 / C code — NOT ORT, see correction above):**

    q++ -Vgcc_ntox86_64 -std=c++17 -I$S/usr/include -I$S/usr/include/onnxruntime -I$S/usr/include/SDL2 \
        app.cpp -o app \
        -L$QNX_TARGET/x86_64/usr/lib -L$S/usr/lib -Wl,-rpath-link,$S/usr/lib -Wl,-rpath,/usr/lib \
        -lcamapi -lSDL2 -lonnxruntime

Put the SDP lib dir *before* `-L$S/usr/lib`. Otherwise the sysroot's `libc++.so` (ABI v1)
replaces q++'s own and you get `undefined reference to std::__2::...`.

**clang + qcc (adds OpenCV):** x86_64 shown. For aarch64le use `--target=aarch64-unknown-nto`,
`-march=armv8-a` instead of `-D__X86_64__`, and `-Vgcc_ntoaarch64le`.

    clang++-21 --target=x86_64-pc-nto -std=c++17 -fPIE -fstack-protector-strong -nostdinc -nostdinc++ \
      -D__QNX__=800 -D__QNXNTO__ -D__unix__ -D__unix -D__ELF__ -D__LITTLEENDIAN__ -D_QNX_SOURCE -D__X86_64__ \
      -isystem $S/usr/include/c++/v1 -isystem $S/usr/include/shims \
      -isystem $(clang++-21 -print-resource-dir)/include -isystem $QNX_TARGET/usr/include \
      -I$S/usr/include -I$S/usr/include/opencv4 -I$S/usr/include/onnxruntime -I$S/usr/include/SDL2 \
      -c app.cpp -o app.o
    qcc -Vgcc_ntox86_64 app.o -o app -L$S/usr/lib -Wl,-rpath-link,$S/usr/lib -Wl,-rpath,/usr/lib \
      -lcamapi -lSDL2 -lonnxruntime -lopencv_dnn -lopencv_videoio -lopencv_imgcodecs -lopencv_imgproc \
      -lopencv_core -lc++ -lc++abi -llocale -lm

## CMake

Files in `cmake/`:
- `libroot.cmake` has no targets, so it is safe inside a toolchain file. It adds the SDP target and
  the apk sysroot to `CMAKE_FIND_ROOT_PATH`, sets `CMAKE_PREFIX_PATH=/usr` and the find modes,
  `PKG_CONFIG_SYSROOT_DIR/LIBDIR`, and `-Wl,-rpath-link,<sysroot>/usr/lib`. It takes `QNX_ARCH`
  (`x86_64`/`aarch64le`) and optionally `QNX_APK_SYSROOT`.
- `qnx-q++.cmake` is a toolchain for qcc/q++ that includes the snippet above.
- `clang-libcxx.cmake` is a toolchain where clang++ compiles C++, qcc compiles C, and qcc links
  with `-lc++ -lc++abi -llocale -lm` from the sysroot. Use it for OpenCV.
- `apk-imported.cmake` adds `qnx::camapi`, `qnx::sensor` and `qnx::sensor_utils`. `include()` it after `project()`.

```cmake
# CMakeLists.txt
include(${CMAKE_SOURCE_DIR}/tools/libroot/cmake/apk-imported.cmake)
find_package(OpenCV 4 REQUIRED CONFIG COMPONENTS core imgproc imgcodecs videoio dnn)  # clang toolchain only
find_package(onnxruntime REQUIRED CONFIG)
find_package(SDL2 REQUIRED CONFIG)
target_link_libraries(app PRIVATE qnx::camapi onnxruntime::onnxruntime SDL2::SDL2 ${OpenCV_LIBS})
```
    source ~/qnx800/qnxsdp-env.sh
    cmake -B build-qnx-x86_64 -DCMAKE_TOOLCHAIN_FILE=tools/libroot/cmake/clang-libcxx.cmake -DQNX_ARCH=x86_64

clearview's own toolchain files (`cmake/nto-x86_64.toolchain.cmake`, `cmake/nto-aarch64le.toolchain.cmake`) include
these through `cmake/nto-shared.cmake`.
`SDL2Config.cmake` hard-requires the static archives, which is why `sdl2-compat-static` is installed.

## Deploying to the QEMU target

The mkqnximage QEMU image is minimal. It has no libc++.so.1, libscreen, libpng16 or any apk library.
It does have libc++.so.2, libc, libm, libgcc_s, libz.so.2 and libsocket.
`target-libs/mkqnximage-qemu-x86_64.txt` lists the 73 sonames found on that image (`ls /proc/boot /lib /usr/lib ...`).
`runtime_libs.py` walks DT_NEEDED (it parses the ELF in Python and runs nothing) and lists or tars
what is missing:

    python3 -I runtime_libs.py x86_64 build/app --target-libs target-libs/mkqnximage-qemu-x86_64.txt --tar /tmp/app-libs.tar
    scp -i ~/theatre-vm/theatre.key -P <port> /tmp/app-libs.tar build/app root@127.0.0.1:/data/home/root/app/
    ssh ... 'cd /data/home/root/app && mkdir -p lib && tar xf app-libs.tar -C lib && LD_LIBRARY_PATH=$PWD/lib ./app'

Size the image for it. The default `/data` is 60 MB, so use `--data-size=600 --data-inodes=6000`.
For a full QSTI/CTI image, run `apk add` on the target instead (same packages, plus the 8.0.3 repo line for OpenCV).

Copy list per library (x86_64, minimal mkqnximage image, a test program using all four):
- **camapi**: `libcamapi.so.1`, `libscreen.so.1`, `libEGL.so.1` (+ the `sensor` service, see below)
- **SDL2**: `libSDL2-2.0.so.0`, `libSDL3.so.0` (dlopen'ed, not in DT_NEEDED)
- **ONNX Runtime** (`probe-c` with SDL+camapi: 98 files, 36.1 MB): `libonnxruntime.so.1`, `libonnx.so`,
  `libonnx_proto.so`, `libprotobuf.so.31`, `libutf8_range.so.31.1.0`, `libutf8_validity.so.31.1.0`,
  `libre2.so.11`, `libflatbuffers.so.25.12.19`, 78 × `libabsl_*.so.2508.0.0`, `libiconv.so.2`,
  `libicuuc.so.76`, `libicudata.so.76`, `libz.so.1`, `libc++.so.1`, `libc++abi.so.1`, `libunwind.so.1`
- **OpenCV core/imgproc/dnn/imgcodecs/videoio** adds about 80 MB: `libopencv_{core,imgproc,dnn,imgcodecs,videoio}.so.412`,
  `libtbb.so.12`, `libopenjp2.so.7`, `libpng16.so.16`, `libwebp*`, `libjxl*`, `libhwy.so.1`, `liblcms2.so.2`,
  `libsharpyuv.so.0`, `libbrotli*`. Of that, videoio alone pulls ffmpeg (`libav{codec,format,util}`,
  `libsw{scale,resample}`, aom, dav1d, SvtAv1Enc, vpx, xvidcore, lame, opus, gsm, soxr, theora,
  vorbis, ogg) and gstreamer + glib (`libgst*-1.0.so.0`, `libglib/gobject/gmodule-2.0`, `libffi`,
  `libintl`, `libpcre2-8`, `liborc`). **If you don't need `cv::VideoCapture`, don't link
  `opencv_videoio`. That removes most of the 115 MB.**

dlopen'ed plugins (SDL video backends, gstreamer/ffmpeg modules, Sensor Framework `dll/` files)
are not in DT_NEEDED and so not in the list. Only the SDL2→SDL3 edge is added by hand.

## Gaps

- **aarch64le builds and links but has not been run** (no aarch64 QEMU startup in this SDP install, no Pi 5 yet).
- **OpenCV/ORT C++ needs the clang route.** There is no QNX-native compiler that matches the apk libc++ ABI.
- **Packages overlap on files.** zlib and zlib-ng both ship `libz.so.1` (x86_64). Removing one later
  could delete a file the other owns. A fresh rebuild avoids this.
- **qnx-screen-virtio comes in as a dependency of qnx-screen.** It is 98 MB in the cache, and links don't use it.
- **The key pin is trust-on-first-use.** QNX publishes the key only on the repo host.

## ONNX Runtime at real-time priority: disable thread spinning
ORT's intra-op worker threads busy-spin between runs by default. At SCHED_FIFO they inherit the
caller's priority and starve everything below them (on QEMU, sshd died). Set
`session.intra_op.allow_spinning` = "0" (and `session.inter_op.allow_spinning` = "0") in the
SessionOptions config entries, and keep `intra_op_num_threads` small, for every ORT session in a
real-time process.
