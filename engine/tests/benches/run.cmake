# From the repository: cmake -DBENCH=initials_entry -P engine/tests/benches/run.cmake
cmake_minimum_required(VERSION 3.16)
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
if(NOT DEFINED BUILD_DIR)
  set(BUILD_DIR "${root}/build/benches")
endif()
if(NOT DEFINED BENCH)
  set(BENCH benches)
endif()
if(WIN32)
  set(sdl "-DSDL2_DIR=${root}/third_party/SDL2-2.30.9/cmake")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -S "${root}/engine" -B "${BUILD_DIR}"
  -DCMAKE_BUILD_TYPE=Release -DWWF_HEADLESS_TESTS=ON ${sdl}
  RESULT_VARIABLE status)
if(status)
  message(FATAL_ERROR "Bench configuration failed (${status})")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" --build "${BUILD_DIR}" --config Release --target "check_${BENCH}"
  RESULT_VARIABLE status)
if(status)
  message(FATAL_ERROR "Bench ${BENCH} failed (${status})")
endif()
