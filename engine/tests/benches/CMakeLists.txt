# Standalone comparisons use the runtime and translation of this build.
add_executable(bench_initials_entry initials_entry/compare.cpp)
target_link_libraries(bench_initials_entry PRIVATE wwf_runtime)
set(initials_state "${CMAKE_CURRENT_BINARY_DIR}/initials.state")
add_custom_command(OUTPUT "${initials_state}"
  COMMAND ${CMAKE_COMMAND} -E remove -f initials.cmos
  COMMAND $<TARGET_FILE:wwf_engine> --no-natives --arcade-boot --headless 6421
          ${SCN_fight_2p_INPUT} --cmos initials.cmos --save-state 6420 initials.state
  DEPENDS "${WWF_XLAT_DIR}/rom.bin" "${PROJECT_SOURCE_DIR}/src/machine/machine.cpp"
          "${PROJECT_SOURCE_DIR}/src/core_machine.cpp"
  VERBATIM)
add_custom_target(check_initials_entry
  COMMAND $<TARGET_FILE:bench_initials_entry> initials.state
  DEPENDS bench_initials_entry "${initials_state}"
  VERBATIM)
add_custom_target(check_benches DEPENDS check_initials_entry)
