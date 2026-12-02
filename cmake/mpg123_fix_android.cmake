# Fix mpg123's CMake port for Android builds. Applied wherever mpg123 is
# built from source; on Apple targets the patched condition is already true.
# Usage: cmake -DMPG123_SOURCE_DIR=<dir> -P mpg123_fix_android.cmake
#
# ports/cmake decides between floating-point and fixed-point decoding by
# asking about the BUILD host's CPU (cmake_host_system_information HAS_FPU),
# except on Windows and Apple arm64 targets. Cross-compiling on an Apple
# silicon Mac, the query reports no FPU, so libmpg123 is configured for
# fixed point together with the NEON64 decoder, and optimize.h stops with
# "Bad decoder choice together with fixed point math!". Every Android ABI
# Amiberry builds (arm64-v8a, x86_64) has an FPU, so Android joins the
# targets that skip the host query.

if(NOT DEFINED MPG123_SOURCE_DIR)
  message(FATAL_ERROR "MPG123_SOURCE_DIR not set")
endif()

set(_file "${MPG123_SOURCE_DIR}/ports/cmake/src/CMakeLists.txt")
file(READ "${_file}" _content)

set(_old "if(WIN32 OR (ARCH_IS_ARM64 AND APPLE))")
set(_new "if(WIN32 OR ANDROID OR (ARCH_IS_ARM64 AND APPLE))")
string(FIND "${_content}" "${_new}" _patched)
if(_patched EQUAL -1)
  string(FIND "${_content}" "${_old}" _found)
  if(_found EQUAL -1)
    message(FATAL_ERROR "mpg123: the FPU check to patch is not in ${_file}")
  endif()
  string(REPLACE "${_old}" "${_new}" _content "${_content}")
  file(WRITE "${_file}" "${_content}")
  message(STATUS "Patched mpg123 for Android (FPU assumed): ${_file}")
endif()
