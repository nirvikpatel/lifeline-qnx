# Builds face_landmarks against the ncnn that ncnn-options.cmake installs into work/ncnn-qnx (static library).
#   cmake -S . -B work/build/app -G Ninja -DCMAKE_TOOLCHAIN_FILE=qnx-x86_64.cmake
cmake_minimum_required(VERSION 3.16)
project(face_landmarks CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Use the ncnn built for QNX in step 6, unless -Dncnn_DIR=... points somewhere else.
if(NOT ncnn_DIR)
  set(ncnn_DIR "${CMAKE_CURRENT_SOURCE_DIR}/work/ncnn-qnx/lib/cmake/ncnn")
endif()
find_package(ncnn REQUIRED CONFIG)
message(STATUS "ncnn ${ncnn_VERSION} from ${ncnn_DIR}")

add_executable(face_landmarks face_landmarks.cpp)
target_compile_options(face_landmarks PRIVATE -Wall -Wextra)
target_link_libraries(face_landmarks PRIVATE ncnn)
