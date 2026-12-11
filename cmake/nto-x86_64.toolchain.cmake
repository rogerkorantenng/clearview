# QNX 8.0 x86_64 (QEMU quick-start image).
#   source ~/qnx800/qnxsdp-env.sh
#   cmake -S . -B build-qnx-x86_64 -DCMAKE_TOOLCHAIN_FILE=cmake/nto-x86_64.toolchain.cmake
# Every clearview binary links ONNX Runtime (through cv_core), and the apk ORT is built against
# LLVM libc++ ABI v1. So C++ is compiled with host clang++ against that libc++ and linked with
# qcc (crt files, ldqnx, libc); see nto-shared.cmake. q++ (GCC 12, libc++ ABI v2) would put two
# C++ runtimes in one process.
set(QNX_ARCH x86_64)
include(${CMAKE_CURRENT_LIST_DIR}/nto-shared.cmake)
