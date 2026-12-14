# CMake toolchain file: build for QNX OS 8.0 on x86_64 with qcc/q++ from the QNX SDP 8.0.
# Load the SDP environment first (qnxsdp-env.bat on Windows, source qnxsdp-env.sh on Linux).

if(NOT DEFINED ENV{QNX_HOST} OR NOT DEFINED ENV{QNX_TARGET})
  message(FATAL_ERROR "QNX_HOST and QNX_TARGET are not set: load the QNX SDP environment first")
endif()

# CMake has built-in QNX support: it passes -V<target> to qcc from CMAKE_<LANG>_COMPILER_TARGET.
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

set(CMAKE_C_COMPILER   "${QNX_HOST}/usr/bin/qcc${_exe}")
set(CMAKE_CXX_COMPILER "${QNX_HOST}/usr/bin/q++${_exe}")
set(CMAKE_C_COMPILER_TARGET   gcc_ntox86_64)
set(CMAKE_CXX_COMPILER_TARGET gcc_ntox86_64_cxx)   # _cxx: LLVM libc++, the C++ library QNX 8.0 ships

# If CMake cannot run its compiler check (on Windows, qcc fails on paths with spaces such as
# C:\Program Files\CMake), it does not learn the pointer size, and ncnn then builds for 32-bit x86.
# qnx-post-project.cmake sets the size right after every project() call.
set(CMAKE_PROJECT_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/qnx-post-project.cmake")

# Look for headers and libraries in the QNX target tree, never in the host's.
set(CMAKE_FIND_ROOT_PATH "${QNX_TARGET}" "${QNX_TARGET}/x86_64")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
set(CMAKE_INSTALL_LIBDIR lib)
