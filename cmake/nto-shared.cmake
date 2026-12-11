# Shared by nto-x86_64.toolchain.cmake and nto-aarch64le.toolchain.cmake.
# Uses the apk sysroot ~/qnx-sysroot-<arch> (ONNX Runtime 1.24.4, SDL2, camapi) and the
# clang-compile / qcc-link toolchain that goes with it. Override the location of that
# toolchain with -DQNX_APK_TOOLCHAIN=<file>.
if(NOT QNX_APK_TOOLCHAIN)
  set(QNX_APK_TOOLCHAIN "${CMAKE_CURRENT_LIST_DIR}/../tools/libroot/cmake/clang-libcxx.cmake")
endif()
if(NOT EXISTS "${QNX_APK_TOOLCHAIN}")
  message(FATAL_ERROR "clang-libcxx.cmake not found at ${QNX_APK_TOOLCHAIN}; pass -DQNX_APK_TOOLCHAIN=")
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES QNX_APK_TOOLCHAIN)
include("${QNX_APK_TOOLCHAIN}")
# The SDP's crtn.o has no .note.GNU-stack, so ld would warn and give every binary an executable
# stack. Nothing here needs one.
string(APPEND CMAKE_EXE_LINKER_FLAGS_INIT " -Wl,-z,noexecstack")
