# QNX 8.0 aarch64le (Raspberry Pi 5 quick-start image).
#   source ~/qnx800/qnxsdp-env.sh
#   cmake -S . -B build-qnx-aarch64le -DCMAKE_TOOLCHAIN_FILE=cmake/nto-aarch64le.toolchain.cmake
set(QNX_ARCH aarch64le)
include(${CMAKE_CURRENT_LIST_DIR}/nto-shared.cmake)
