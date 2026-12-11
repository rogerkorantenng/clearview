cmake_minimum_required(VERSION 3.16)
project(clearview CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()
add_compile_options(-Wall -Wextra)

if(CMAKE_SYSTEM_NAME STREQUAL "QNX")
  set(CLEARVIEW_QNX ON)
else()
  set(CLEARVIEW_QNX OFF)
endif()

# ONNX Runtime: on QNX from the apk sysroot (onnxruntime-dev 1.24.4), on the
# host from third_party/onnxruntime-linux-x64-1.24.4 (same version).
if(CLEARVIEW_QNX)
  get_filename_component(_apk_dir "${QNX_APK_TOOLCHAIN}" DIRECTORY)
  include(${_apk_dir}/apk-imported.cmake)
  set(QNX_SYSROOT ${QNX_APK_SYSROOT})
endif()
set(ORT_ROOT "${CMAKE_SOURCE_DIR}/third_party/onnxruntime-linux-x64-1.24.4" CACHE PATH "ONNX Runtime root")
find_path(ORT_INCLUDE onnxruntime_cxx_api.h
  HINTS ${ORT_ROOT}/include ${QNX_SYSROOT}/usr/include/onnxruntime ${QNX_SYSROOT}/usr/include)
find_library(ORT_LIB onnxruntime HINTS ${ORT_ROOT}/lib ${QNX_SYSROOT}/usr/lib)

# SDL2 (QNX: sdl2-compat over SDL3 from apk; host: any SDL2).
find_package(SDL2 QUIET)
if(NOT SDL2_FOUND)
  find_path(SDL2_INCLUDE_DIRS SDL.h PATH_SUFFIXES SDL2
    HINTS $ENV{HOMEBREW_PREFIX}/opt/sdl2/include ${QNX_SYSROOT}/usr/include)
  find_library(SDL2_LIBRARIES SDL2 HINTS $ENV{HOMEBREW_PREFIX}/opt/sdl2/lib ${QNX_SYSROOT}/usr/lib)
endif()

# ---- portable core ----------------------------------------------------------
add_library(cv_core STATIC
  src/core/gate.cpp
  src/core/quality.cpp
  src/core/frame_ring.cpp
  src/core/cvs_model.cpp)
target_include_directories(cv_core PUBLIC src)
if(ORT_INCLUDE AND ORT_LIB)
  target_compile_definitions(cv_core PUBLIC CLEARVIEW_WITH_ORT)
  target_include_directories(cv_core PUBLIC ${ORT_INCLUDE})
  target_link_libraries(cv_core PUBLIC ${ORT_LIB})
  message(STATUS "ONNX Runtime: ${ORT_LIB}")
else()
  message(WARNING "ONNX Runtime not found: cv-reader will refuse to start")
endif()
if(NOT CLEARVIEW_QNX)
  target_link_libraries(cv_core PUBLIC rt pthread)
endif()

# ---- OS layer ---------------------------------------------------------------
if(CLEARVIEW_QNX)
  add_library(cv_platform STATIC
    src/os/qnx/qnx_platform.cpp
    src/os/qnx/state_resmgr.cpp)
  # libham: HAM client API; libslog2: system logger; libcamapi in cv-scope.
  target_link_libraries(cv_platform PUBLIC cv_core ham slog2 secpol)
else()
  add_library(cv_platform STATIC src/os/host/host_platform.cpp)
  target_link_libraries(cv_platform PUBLIC cv_core)
endif()

# ---- processes --------------------------------------------------------------
add_executable(cv-gate src/apps/cv_gate.cpp)
target_link_libraries(cv-gate cv_platform)

add_executable(cv-state src/apps/cv_state.cpp)
target_link_libraries(cv-state cv_platform)

add_executable(cv-reader src/apps/cv_reader.cpp)
target_link_libraries(cv-reader cv_platform)

if(CLEARVIEW_QNX)
  add_executable(cv-scope src/apps/cv_scope.cpp src/os/qnx/camapi_source.cpp src/apps/raw_source.cpp)
  target_compile_definitions(cv-scope PRIVATE CLEARVIEW_CAMAPI)
  target_link_libraries(cv-scope cv_platform qnx::camapi)
  add_executable(cv-ham src/os/qnx/cv_ham.cpp)
  target_link_libraries(cv-ham cv_platform)
else()
  find_package(OpenCV QUIET COMPONENTS core imgproc videoio)
  add_executable(cv-scope src/apps/cv_scope.cpp src/apps/raw_source.cpp)
  if(OpenCV_FOUND)
    target_sources(cv-scope PRIVATE src/os/host/video_source.cpp)
    target_compile_definitions(cv-scope PRIVATE CLEARVIEW_OPENCV_VIDEO)
    target_include_directories(cv-scope PRIVATE ${OpenCV_INCLUDE_DIRS})
    target_link_libraries(cv-scope ${OpenCV_LIBS})
  endif()
  target_link_libraries(cv-scope cv_platform)
  add_executable(cv-launch src/os/host/cv_launch.cpp)
  target_link_libraries(cv-launch cv_platform)
endif()

if(SDL2_INCLUDE_DIRS AND SDL2_LIBRARIES)
  add_executable(cv-monitor src/ui/cv_monitor.cpp src/ui/font.cpp src/ui/scope_canvas.cpp)
  target_include_directories(cv-monitor PRIVATE ${SDL2_INCLUDE_DIRS} third_party/stb)
  target_link_libraries(cv-monitor cv_platform ${SDL2_LIBRARIES})
  add_executable(cv-voice src/apps/cv_voice.cpp)
  target_include_directories(cv-voice PRIVATE ${SDL2_INCLUDE_DIRS})
  target_link_libraries(cv-voice cv_platform ${SDL2_LIBRARIES})
else()
  message(WARNING "SDL2 not found: cv-monitor and cv-voice not built")
endif()

# Offline: run reader + gate in one process over a video, with the video's own clock.
if(NOT CLEARVIEW_QNX AND OpenCV_FOUND)
  add_executable(cv-quality tools/replay/cv_quality.cpp)
  target_include_directories(cv-quality PRIVATE ${OpenCV_INCLUDE_DIRS})
  target_link_libraries(cv-quality cv_core ${OpenCV_LIBS} opencv_imgcodecs)
  add_executable(cv-replay tools/replay/cv_replay.cpp)
  target_compile_definitions(cv-replay PRIVATE CLEARVIEW_OPENCV_VIDEO)
  target_include_directories(cv-replay PRIVATE ${OpenCV_INCLUDE_DIRS})
  target_link_libraries(cv-replay cv_core ${OpenCV_LIBS})
endif()
if(CLEARVIEW_QNX)
  # Raw-frame replay for host/QNX parity: same model, same gate, no OpenCV.
  add_executable(cv-replay tools/replay/cv_replay.cpp)
  target_link_libraries(cv-replay cv_core)
  # Target checks only: the unprivileged priority attack (tools/qemu/).
  add_executable(cv-spin tools/qemu/cv_spin.cpp)
  add_executable(cv-snap tools/qemu/cv_snap.cpp)
  target_link_libraries(cv-snap cv_platform)
  # The hostile-reader suite: run in cv_reader_t, every attempt must be refused.
  add_executable(cv-turncoat tools/qemu/cv_turncoat.cpp)
  target_link_libraries(cv-turncoat cv_platform qnx::camapi socket)
endif()

# ---- tests ------------------------------------------------------------------
if(NOT CLEARVIEW_QNX)
  enable_testing()
  add_executable(cv-tests tests/check_main.cpp tests/test_gate.cpp tests/test_quality.cpp
    tests/test_ring.cpp tests/test_preprocess.cpp)
  target_link_libraries(cv-tests cv_core)
  # Test data is opened by absolute path, so cv-tests also passes when run by hand from build/.
  target_compile_definitions(cv-tests PRIVATE CV_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  add_test(NAME unit COMMAND cv-tests WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # Real processes, real clip, injected faults. Skips itself if the model or clip is absent.
  add_test(NAME e2e_host COMMAND python3 ${CMAKE_SOURCE_DIR}/tests/e2e_host.py WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  set_tests_properties(e2e_host PROPERTIES TIMEOUT 180 RUN_SERIAL TRUE SKIP_RETURN_CODE 77)
endif()
