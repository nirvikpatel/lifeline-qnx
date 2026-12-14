# Toolchain file: QNX OS 8.0, x86_64, qcc/q++ from the SDP.
# Load the SDP environment first (. .\tools\env.ps1 on Windows, source qnxsdp-env.sh on Linux).
# On Windows, qcc rejects source paths containing spaces ("Invalid argument"), so keep the repo in a path
# without spaces. The same limitation makes CMake's "Detecting compiler ABI info" step report "failed",
# because CMake's probe sources live under "C:/Program Files/CMake"; that message is harmless.

if(NOT DEFINED ENV{QNX_HOST} OR NOT DEFINED ENV{QNX_TARGET})
  message(FATAL_ERROR "QNX_HOST/QNX_TARGET not set: load the SDP environment (tools/env.ps1) first")
endif()

set(CMAKE_SYSTEM_NAME QNX)
set(CMAKE_SYSTEM_VERSION 8.0.0)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

file(TO_CMAKE_PATH "$ENV{QNX_HOST}" QNX_HOST)
file(TO_CMAKE_PATH "$ENV{QNX_TARGET}" QNX_TARGET)

if(CMAKE_HOST_WIN32)
  set(_exe ".exe")
else()
  set(_exe "")
endif()

# CMake's QNX platform passes -V<target> from CMAKE_<LANG>_COMPILER_TARGET.
set(CMAKE_C_COMPILER   "${QNX_HOST}/usr/bin/qcc${_exe}")
set(CMAKE_CXX_COMPILER "${QNX_HOST}/usr/bin/q++${_exe}")
set(CMAKE_C_COMPILER_TARGET   gcc_ntox86_64)
# _cxx = LLVM libc++ (the C++ runtime QNX ships on the target and uses for its prebuilt packages).
set(CMAKE_CXX_COMPILER_TARGET gcc_ntox86_64_cxx)

# The failed ABI probe (see above) leaves the pointer size unknown, which makes projects such as ncnn
# treat the target as 32-bit. x86_64 is LP64; qnx-post-project.cmake sets the size right after project().
set(CMAKE_PROJECT_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/qnx-post-project.cmake")
set(CMAKE_INSTALL_LIBDIR lib)

set(CMAKE_FIND_ROOT_PATH "${QNX_TARGET}" "${QNX_TARGET}/x86_64")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
