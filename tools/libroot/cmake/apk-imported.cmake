# apk-imported.cmake - imported targets for apk libraries that ship no CMake config.
# include() after project(); needs QNX_APK_SYSROOT from libroot.cmake (via the toolchain).
#   target_link_libraries(app PRIVATE qnx::camapi)
include_guard(GLOBAL)
if(NOT QNX_APK_SYSROOT)
  message(FATAL_ERROR "QNX_APK_SYSROOT unset: configure with a toolchain that includes libroot.cmake")
endif()
set(_qnx_apk_lib "${QNX_APK_SYSROOT}/usr/lib")
foreach(_t camapi sensor sensor_utils)
  if(_t STREQUAL "camapi")
    set(_so "libcamapi.so.1")
  else()
    set(_so "lib${_t}.so")
  endif()
  if(NOT TARGET qnx::${_t} AND EXISTS "${_qnx_apk_lib}/${_so}")
    add_library(qnx::${_t} SHARED IMPORTED GLOBAL)
    set_target_properties(qnx::${_t} PROPERTIES
      IMPORTED_LOCATION "${_qnx_apk_lib}/${_so}"
      INTERFACE_INCLUDE_DIRECTORIES "${QNX_APK_SYSROOT}/usr/include")
  endif()
endforeach()
