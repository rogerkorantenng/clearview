# libroot.cmake - make the apk sysroot (~/qnx-sysroot-<arch>) visible to find_package().
#
# include() it from a QNX toolchain file (after CMAKE_SYSTEM_PROCESSOR is set), or use
# one of the ready toolchains next to it:
#   qnx-q++.cmake        q++ (GCC 12, SDP libc++ ABI v2): camapi, SDL2, ONNX Runtime, C code
#   clang-libcxx.cmake  clang++ + apk libc++ ABI v1: everything above plus the OpenCV C++ API
#
# Inputs (cache or -D):
#   QNX_ARCH          x86_64 | aarch64le   (default: from CMAKE_SYSTEM_PROCESSOR)
#   QNX_APK_SYSROOT   sysroot dir          (default: $ENV{HOME}/qnx-sysroot-${QNX_ARCH})
# Outputs:
#   QNX_APK_SYSROOT, QNX_APK_LIBDIR, QNX_SDP_TARGET
# Imported targets (qnx::camapi, qnx::sensor) come from apk-imported.cmake,
# which a CMakeLists.txt includes after project(); toolchain files cannot add targets.
include_guard(GLOBAL)

if(NOT QNX_ARCH)
  if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|aarch64le|arm64)$")
    set(QNX_ARCH aarch64le)
  else()
    set(QNX_ARCH x86_64)
  endif()
endif()
set(QNX_ARCH "${QNX_ARCH}" CACHE STRING "QNX target arch (x86_64 or aarch64le)")

if(NOT QNX_APK_SYSROOT)
  set(QNX_APK_SYSROOT "$ENV{HOME}/qnx-sysroot-${QNX_ARCH}")
endif()
set(QNX_APK_SYSROOT "${QNX_APK_SYSROOT}" CACHE PATH "apk sysroot built by tools/libroot/apk_libroot.py")
if(NOT EXISTS "${QNX_APK_SYSROOT}/PACKAGES.txt")
  message(FATAL_ERROR "No apk sysroot at ${QNX_APK_SYSROOT}. Run: "
          "python3 -I tools/libroot/apk_libroot.py ${QNX_ARCH}")
endif()

if(DEFINED ENV{QNX_TARGET})
  set(QNX_SDP_TARGET "$ENV{QNX_TARGET}")
else()
  set(QNX_SDP_TARGET "$ENV{HOME}/qnx800/target/qnx")
endif()

set(QNX_APK_LIBDIR "${QNX_APK_SYSROOT}/usr/lib")

# Search the SDP target first, then the apk sysroot. Packages are installed under /usr.
list(APPEND CMAKE_FIND_ROOT_PATH "${QNX_SDP_TARGET}" "${QNX_SDP_TARGET}/${QNX_ARCH}" "${QNX_APK_SYSROOT}")
list(REMOVE_DUPLICATES CMAKE_FIND_ROOT_PATH)
list(APPEND CMAKE_PREFIX_PATH "/usr")   # re-rooted under each CMAKE_FIND_ROOT_PATH entry
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# pkg-config, for projects that use it instead of CMake configs
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${QNX_APK_SYSROOT}")
set(ENV{PKG_CONFIG_LIBDIR} "${QNX_APK_LIBDIR}/pkgconfig:${QNX_APK_SYSROOT}/usr/share/pkgconfig")

# The apk libraries pull in ~200 transitive .so files (OpenCV -> ffmpeg/gstreamer,
# ORT -> abseil/protobuf/re2). Let the linker resolve them inside the sysroot, and
# point the runtime search path at /usr/lib where apk installs them on the target.
string(APPEND CMAKE_EXE_LINKER_FLAGS_INIT    " -Wl,-rpath-link,${QNX_APK_LIBDIR}")
string(APPEND CMAKE_SHARED_LINKER_FLAGS_INIT " -Wl,-rpath-link,${QNX_APK_LIBDIR}")

# try_compile() projects re-read the toolchain; pass the arch and sysroot through.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES QNX_ARCH QNX_APK_SYSROOT)
