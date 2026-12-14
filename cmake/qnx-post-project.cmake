# Included after every project() call (CMAKE_PROJECT_INCLUDE, set in qnx-x86_64.cmake).
# On Windows CMake's compiler ABI probe fails (qcc rejects the probe path under "C:/Program Files"), so the
# pointer size stays unknown. QNX x86_64 is LP64.
if(NOT CMAKE_SIZEOF_VOID_P)
  set(CMAKE_SIZEOF_VOID_P 8)
  set(CMAKE_C_SIZEOF_DATA_PTR 8)
  set(CMAKE_CXX_SIZEOF_DATA_PTR 8)
endif()
