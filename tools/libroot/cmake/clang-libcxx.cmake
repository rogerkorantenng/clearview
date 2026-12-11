# Toolchain: host clang++ for C++ against the apk's LLVM libc++ (ABI v1, std::__1),
# qcc for C and for linking. Required for the OpenCV C++ API (and any other apk C++
# library whose interface passes std:: types).
#   source ~/qnx800/qnxsdp-env.sh
#   cmake -B build -DCMAKE_TOOLCHAIN_FILE=<_sysroot>/cmake/clang-libcxx.cmake -DQNX_ARCH=x86_64
# Why: the apk libraries are built with LLVM 22 libc++ ABI v1; the SDP's q++ is GCC 12 with
# libc++ ABI v2, and GCC 12 cannot parse libc++ 22 headers (they need GCC 15 / clang 20+).
# The host clang has no QNX driver, so it runs as a generic ELF compiler with the macros and
# include order qcc uses; qcc does the link (crt files, ldqnx, libc). See ../README.md.
set(CMAKE_SYSTEM_NAME QNX)
set(CMAKE_SYSTEM_VERSION 8.0.0)
if(NOT QNX_ARCH)
  set(QNX_ARCH x86_64)
endif()
if(QNX_ARCH STREQUAL "aarch64le")
  set(CMAKE_SYSTEM_PROCESSOR aarch64)
  set(_qnx_v gcc_ntoaarch64le)
  set(_qnx_triple aarch64-unknown-nto)
  set(_qnx_archflags "-march=armv8-a")
else()
  set(CMAKE_SYSTEM_PROCESSOR x86_64)
  set(_qnx_v gcc_ntox86_64)
  set(_qnx_triple x86_64-pc-nto)
  set(_qnx_archflags "-D__X86_64__")
endif()
if(NOT DEFINED ENV{QNX_HOST})
  message(FATAL_ERROR "source ~/qnx800/qnxsdp-env.sh first")
endif()
if(NOT QNX_APK_CLANGXX)
  find_program(QNX_APK_CLANGXX NAMES clang++-21 clang++-22 clang++-20 clang++ REQUIRED)
endif()
execute_process(COMMAND "${QNX_APK_CLANGXX}" -print-resource-dir
                OUTPUT_VARIABLE _clang_res OUTPUT_STRIP_TRAILING_WHITESPACE)

include("${CMAKE_CURRENT_LIST_DIR}/libroot.cmake")

set(CMAKE_C_COMPILER "$ENV{QNX_HOST}/usr/bin/qcc")
set(CMAKE_C_COMPILER_TARGET ${_qnx_v})
set(CMAKE_CXX_COMPILER "${QNX_APK_CLANGXX}")
set(CMAKE_CXX_COMPILER_TARGET ${_qnx_triple})

set(CMAKE_CXX_FLAGS_INIT "-fPIE -fstack-protector-strong -nostdinc -nostdinc++ \
-D__QNX__=800 -D__QNXNTO__ -D__unix__ -D__unix -D__ELF__ -D__LITTLEENDIAN__ -D_QNX_SOURCE ${_qnx_archflags} \
-isystem ${QNX_APK_SYSROOT}/usr/include/c++/v1 -isystem ${QNX_APK_SYSROOT}/usr/include/shims \
-isystem ${_clang_res}/include -isystem ${QNX_SDP_TARGET}/usr/include")

# qcc links: QNX crt files, ldqnx-64.so.2, libc. Add the apk libc++ (ABI v1) explicitly.
set(_qcc "$ENV{QNX_HOST}/usr/bin/qcc -V${_qnx_v}")
set(_qnx_cxxrt "-L${QNX_APK_LIBDIR} -lc++ -lc++abi -llocale -lm")
set(CMAKE_CXX_LINK_EXECUTABLE
    "${_qcc} <FLAGS> <CMAKE_CXX_LINK_FLAGS> <LINK_FLAGS> <OBJECTS> -o <TARGET> <LINK_LIBRARIES> ${_qnx_cxxrt}")
set(CMAKE_CXX_CREATE_SHARED_LIBRARY
    "${_qcc} -shared <CMAKE_SHARED_LIBRARY_CXX_FLAGS> <LANGUAGE_COMPILE_FLAGS> <LINK_FLAGS> <CMAKE_SHARED_LIBRARY_SONAME_CXX_FLAG><TARGET_SONAME> -o <TARGET> <OBJECTS> <LINK_LIBRARIES> ${_qnx_cxxrt}")
set(CMAKE_CXX_COMPILER_WORKS TRUE)   # the check would run a QNX binary's link via clang
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES QNX_APK_CLANGXX)
