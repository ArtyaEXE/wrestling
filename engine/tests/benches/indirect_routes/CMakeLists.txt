set(modules ADJUST ANIM AUDIT BAKGND BAM BRET CROWD DCSSOUND DISPLAY DOINK DRONE GETUP HSTD LEX MAIN MENU
            MPROC RAZOR REACT1 ROPES SHAWN SPECIAL STRING TAKER TEST WRESTLE YOKO)
set(review "${CMAKE_CURRENT_BINARY_DIR}/map")
set(generated "${CMAKE_CURRENT_BINARY_DIR}/checked")
set(tools "${PROJECT_SOURCE_DIR}/../tools")
foreach(module IN LISTS modules)
  list(APPEND copies "${generated}/gsp_${module}.c")
  list(APPEND originals "${WWF_XLAT_DIR}/gsp_${module}.c")
endforeach()
add_custom_command(OUTPUT ${copies}
  COMMAND ${Python3_EXECUTABLE} "${tools}/source_map.py" --build "${CMAKE_BINARY_DIR}" --out "${review}"
  COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/instrument.py" "${WWF_XLAT_DIR}" "${review}" "${generated}" ${modules}
  DEPENDS wwf_engine ${originals} "${WWF_XLAT_DIR}/rom.bin" "${tools}/source_map.py" "${tools}/indirect_map.py"
          "${tools}/indirect_review.py" "${tools}/process_wakes.py" "${CMAKE_CURRENT_SOURCE_DIR}/instrument.py"
  VERBATIM)
add_executable(bench_indirect_routes EXCLUDE_FROM_ALL "${PROJECT_SOURCE_DIR}/src/main.cpp" ${copies})
target_compile_definitions(bench_indirect_routes PRIVATE SDL_MAIN_HANDLED)
target_link_libraries(bench_indirect_routes PRIVATE wwf_runtime wwf_xgame)
if(MSVC)
  target_compile_options(bench_indirect_routes PRIVATE /wd4102 /wd4065)
endif()
add_custom_target(check_indirect_routes
  COMMAND ${CMAKE_COMMAND} -DPROBE=$<TARGET_FILE:bench_indirect_routes> -P "${CMAKE_CURRENT_SOURCE_DIR}/check.cmake"
  DEPENDS bench_indirect_routes VERBATIM)
add_dependencies(check_benches check_indirect_routes)
