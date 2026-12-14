# Included after every project() call (CMAKE_PROJECT_INCLUDE in qnx-x86_64.cmake).
# QNX on x86_64 is a 64-bit (LP64) target. When CMake's compiler check could not run, the pointer size is empty;
# set it, so that projects such as ncnn do not fall back to 32-bit x86 code.
if(NOT CMAKE_SIZEOF_VOID_P)
  message(STATUS "Pointer size unknown (the compiler check did not run): setting it to 8 for QNX x86_64")
  set(CMAKE_SIZEOF_VOID_P 8)
  set(CMAKE_C_SIZEOF_DATA_PTR 8)
  set(CMAKE_CXX_SIZEOF_DATA_PTR 8)
endif()
