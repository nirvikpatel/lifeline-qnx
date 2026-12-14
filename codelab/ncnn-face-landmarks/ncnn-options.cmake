# Initial cache for building ncnn 20261020 for QNX OS 8.0 x86_64. Use it from the codelab folder:
#   cmake -C ncnn-options.cmake -S work/ncnn -B work/build/ncnn -G Ninja
# The paths are taken from this file's folder, so the command is the same on Windows and Linux.

set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/qnx-x86_64.cmake" CACHE FILEPATH "QNX OS 8.0 x86_64, qcc/q++")
set(CMAKE_INSTALL_PREFIX "${CMAKE_CURRENT_LIST_DIR}/work/ncnn-qnx" CACHE PATH "where cmake --install puts ncnn")
set(CMAKE_BUILD_TYPE Release CACHE STRING "")
# ncnn stamps itself with the build date unless told its version; this is the release we build.
set(NCNN_VERSION 20261020 CACHE STRING "")

set(NCNN_SHARED_LIB OFF CACHE BOOL "a static library: nothing extra to copy to the target")
set(NCNN_VULKAN OFF CACHE BOOL "no GPU: the QNX VM has no Vulkan driver")
set(NCNN_OPENMP OFF CACHE BOOL "no OpenMP: every layer runs on the calling thread")
set(NCNN_BUILD_TOOLS OFF CACHE BOOL "")
set(NCNN_BUILD_EXAMPLES OFF CACHE BOOL "")
set(NCNN_BUILD_TESTS OFF CACHE BOOL "")
set(NCNN_BUILD_BENCHMARK OFF CACHE BOOL "")

# x86 kernels: ncnn compiles SSE, AVX, AVX2/FMA variants and picks the best one at run time (NCNN_RUNTIME_CPU).
# The QNX SDP's gcc 12 cannot build the newest variants, and laptop CPUs rarely have AVX-512, so leave them out.
set(NCNN_AVX512 OFF CACHE BOOL "")
set(NCNN_AVXVNNI OFF CACHE BOOL "")
set(NCNN_AVXVNNIINT8 OFF CACHE BOOL "")
set(NCNN_AVXVNNIINT16 OFF CACHE BOOL "")
set(NCNN_AVXNECONVERT OFF CACHE BOOL "")
set(NCNN_FMA4 OFF CACHE BOOL "")

# Build only the layers the face landmark model needs: a third of the build time and half the library size.
# Delete this line to build all layers, for example to run other models.
include("${CMAKE_CURRENT_LIST_DIR}/ncnn-layers.cmake")
