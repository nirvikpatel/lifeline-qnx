cmake_minimum_required(VERSION 3.25)
project(lifeline VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_compile_options(-Wall -Wextra)
if(CMAKE_SYSTEM_NAME STREQUAL "QNX")
  # Expose POSIX and QNX extensions while compiling as strict C11.
  add_compile_definitions(_QNX_SOURCE)
endif()

# ---------------------------------------------------------------- common library (Task 2)
add_library(lf_common STATIC common/lf_time.c common/lf_shm.c common/lf_log.c common/lf_conf.c
  common/lf_frame.c common/lf_ring.c)
target_include_directories(lf_common PUBLIC common)
if(CMAKE_SYSTEM_NAME STREQUAL "QNX")
  target_sources(lf_common PRIVATE common/lf_ipc.c)
  target_link_libraries(lf_common PUBLIC slog2 socket)
endif()

install(FILES config/lifeline.conf DESTINATION config)
install(PROGRAMS tools/itest_ef.sh DESTINATION tools)
install(FILES system/slm-lifeline.xml DESTINATION system)
install(PROGRAMS system/start.sh system/stop.sh DESTINATION system)
# SDP tools the VM image lacks (G4, docs/SETUP.md): deployed next to the system, not built here.
if(CMAKE_SYSTEM_NAME STREQUAL "QNX")
  install(PROGRAMS "$ENV{QNX_TARGET}/x86_64/usr/sbin/slm" "$ENV{QNX_TARGET}/x86_64/bin/slmctl"
    "$ENV{QNX_TARGET}/x86_64/usr/bin/traceprinter" "$ENV{QNX_TARGET}/x86_64/bin/secpolpush" DESTINATION sdp)
endif()

# ---------------------------------------------------------------- processes
add_executable(camrx camrx/main.c)
target_link_libraries(camrx PRIVATE lf_common)
install(TARGETS camrx RUNTIME DESTINATION bin)

# dsm_ai pure modules (no QNX or ncnn calls): image math, BlazeFace decoding, head pose, gaze.
set(LF_EIGEN_DIR "${CMAKE_SOURCE_DIR}/third_party/qnx-x86_64/eigen3")
add_library(dsm_core STATIC dsm_ai/image/warp.cpp dsm_ai/face/blazeface.cpp dsm_ai/face/landmarks.cpp
  dsm_ai/pose/head_pose.cpp dsm_ai/gaze/gaze.cpp)
target_include_directories(dsm_core PUBLIC dsm_ai common)
target_include_directories(dsm_core SYSTEM PUBLIC "${LF_EIGEN_DIR}")
target_compile_definitions(dsm_core PUBLIC EIGEN_MPL2_ONLY EIGEN_DONT_PARALLELIZE)
install(FILES models/canonical_face_model.obj DESTINATION models OPTIONAL)

# Pure decision and plant modules (no QNX calls; unit-tested on the VM).
add_library(veh_core STATIC vehsim/core/vehmodel.c)
target_include_directories(veh_core PUBLIC vehsim/core)
target_link_libraries(veh_core PUBLIC m)
add_library(sup_core STATIC supervisor/core/sup_core.c)
target_link_libraries(sup_core PUBLIC lf_common)
add_library(vctl_core STATIC vctl/core/vctl_core.c)
target_link_libraries(vctl_core PUBLIC lf_common m)

if(CMAKE_SYSTEM_NAME STREQUAL "QNX")
  add_executable(vehsim vehsim/main.c)
  target_link_libraries(vehsim PRIVATE veh_core lf_common)
  add_executable(supervisor supervisor/main.c)
  target_link_libraries(supervisor PRIVATE sup_core lf_common)
  add_executable(vctl vctl/main.c)
  target_link_libraries(vctl PRIVATE vctl_core lf_common)
  add_executable(fallback_brake fallback_brake/main.c)
  target_link_libraries(fallback_brake PRIVATE vctl_core lf_common)  # pure-C path and lateral helpers only
  add_executable(ecall ecall/main.c)
  target_link_libraries(ecall PRIVATE sup_core lf_common m)
  add_executable(bridge bridge/main.c bridge/ws.c)
  target_link_libraries(bridge PRIVATE sup_core lf_common)
  install(TARGETS vehsim supervisor vctl fallback_brake ecall bridge RUNTIME DESTINATION bin)
  install(DIRECTORY bridge/web/ DESTINATION web)
endif()

# ---------------------------------------------------------------- unit tests (run on the VM by tools/test.py)
set(LF_TESTS test_seqlock test_conf test_frame test_sup_core test_vctl_core test_ws)
foreach(t IN LISTS LF_TESTS)
  add_executable(${t} tests/${t}.c)
  target_include_directories(${t} PRIVATE tests)
  target_link_libraries(${t} PRIVATE lf_common m)
endforeach()
target_link_libraries(test_sup_core PRIVATE sup_core)
target_link_libraries(test_vctl_core PRIVATE vctl_core veh_core)
target_sources(test_ws PRIVATE bridge/ws.c)
set(LF_CXX_TESTS test_warp test_blazeface test_head_pose test_gaze)
foreach(t IN LISTS LF_CXX_TESTS)
  add_executable(${t} tests/${t}.cpp)
  target_include_directories(${t} PRIVATE tests)
  target_link_libraries(${t} PRIVATE dsm_core lf_common m)
endforeach()
install(TARGETS ${LF_TESTS} ${LF_CXX_TESTS} RUNTIME DESTINATION tests)

# ---------------------------------------------------------------- probes (Task 1)
# Task 1.2: toolchain check, prints the same fields as `uname -a` on the VM.
add_executable(hello tools/probes/hello.c)

# Task 1.3 (G1): periodic timer lateness probe.
add_executable(timer_probe tools/probes/timer_probe.c)

add_executable(clock_info tools/probes/clock_info.c)
add_executable(cpu_features tools/probes/cpu_features.c)
add_executable(clock_rate tools/probes/clock_rate.c)
if(CMAKE_SYSTEM_NAME STREQUAL "QNX")
  add_executable(fake_ai tools/probes/fake_ai.c)
  target_link_libraries(fake_ai PRIVATE lf_common)
  add_executable(forge_actuator tools/faults/forge_actuator.c)
  target_link_libraries(forge_actuator PRIVATE lf_common)
  add_executable(hog tools/hog/hog.c)
  add_executable(lfnow tools/probes/lfnow.c)
  add_executable(lfinput tools/probes/lfinput.c)
  target_link_libraries(lfinput PRIVATE lf_common)
  add_executable(lfrec tools/probes/lfrec.c)
  target_link_libraries(lfrec PRIVATE sup_core lf_common)
  add_executable(lfhist tools/probes/lfhist.c)
  target_link_libraries(lfhist PRIVATE lf_common)
  install(TARGETS fake_ai forge_actuator hog lfnow lfinput lfrec lfhist RUNTIME DESTINATION bin)
endif()

install(TARGETS hello timer_probe clock_info cpu_features clock_rate RUNTIME DESTINATION bin)

# stb_image (vendored single header) for JPEG decoding; third-party code, so its warnings are not ours.
add_library(stb_image STATIC tools/probes/stb_image_impl.c)
target_include_directories(stb_image SYSTEM PUBLIC third_party/stb)
target_compile_options(stb_image PRIVATE -w)

# Task 1.4 (G2): minimal frame receiver.
add_executable(camrx_probe tools/probes/camrx_probe.c)
target_link_libraries(camrx_probe PRIVATE stb_image m)
if(CMAKE_SYSTEM_NAME STREQUAL "QNX")
  target_link_libraries(camrx_probe PRIVATE socket)
endif()
install(TARGETS camrx_probe RUNTIME DESTINATION bin)

# ncnn, built for QNX by tools/fetch_deps.py into third_party/qnx-x86_64/ncnn (static library).
set(LF_NCNN_DIR "${CMAKE_SOURCE_DIR}/third_party/qnx-x86_64/ncnn/lib/cmake/ncnn")
if(CMAKE_SYSTEM_NAME STREQUAL "QNX" AND EXISTS "${LF_NCNN_DIR}/ncnnConfig.cmake")
  set(ncnn_DIR "${LF_NCNN_DIR}")
  find_package(ncnn REQUIRED CONFIG)

  # Task 1.5 (G3): landmark model inference time.
  add_executable(ai_probe tools/probes/ai_probe.cpp)
  target_link_libraries(ai_probe PRIVATE ncnn)
  install(TARGETS ai_probe RUNTIME DESTINATION bin)
  install(FILES models/face_landmark.ncnn.param models/face_landmark.ncnn.bin
    models/face_detector.ncnn.param models/face_detector.ncnn.bin DESTINATION models OPTIONAL)

  # Task 4: driver-state AI.
  add_executable(dsm_ai dsm_ai/main.cpp dsm_ai/pipeline.cpp)
  target_link_libraries(dsm_ai PRIVATE dsm_core ncnn stb_image lf_common m)
  install(TARGETS dsm_ai RUNTIME DESTINATION bin)
else()
  message(STATUS "ncnn not staged (run python tools/fetch_deps.py): skipping ai_probe")
endif()
