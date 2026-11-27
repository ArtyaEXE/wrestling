# A separate coverage pass exercises each selectable wrestler with deterministic cabinet input.
add_executable(bench_anim_coverage anim_coverage/matches.cpp)
target_link_libraries(bench_anim_coverage PRIVATE wwf_runtime)
file(RELATIVE_PATH bench_combos "${CMAKE_CURRENT_BINARY_DIR}" "${COMBOS}")
target_compile_definitions(bench_anim_coverage PRIVATE WWF_BENCH_IMAGES="${bench_images}" WWF_BENCH_COMBOS="${bench_combos}")
add_custom_target(check_anim_coverage
  COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_LIST_DIR}/summary.cmake" VERBATIM)
set(coverage_roster BRET RAZOR TAKER YOKO SHAWN BAM DOINK ADAM LEX)
foreach(fighter DOINK RAZOR TAKER YOKO SHAWN BAM BRET LEX)
  list(FIND coverage_roster "${fighter}" wrestler)
  foreach(mode solo versus rumble)
    if(mode STREQUAL "solo")
      set(input ${PICK} ${PICK_${fighter}} --input 2370,5,punch1 --input 2600,5,punch1 --input 2900,5,punch1)
    else()
      set(input ${TWO_PLAYER_START} ${PICK_${fighter}} --input 2370,5,punch1
          --input 2330,5,right2 --input 2380,5,punch2)
      if(mode STREQUAL "rumble")
        list(APPEND input --input 2450,5,down1 --input 2460,5,down2)
      endif()
      list(APPEND input --input 2520,5,punch1 --input 2530,5,punch2
                        --input 2800,5,punch1 --input 2820,5,punch2)
    endif()
    set(case "coverage_${fighter}_${mode}")
    add_custom_target(${case}
      COMMAND $<TARGET_FILE:bench_anim_coverage> ${fighter} ${wrestler} ${mode} ${input}
      DEPENDS bench_anim_coverage VERBATIM)
    add_dependencies(check_anim_coverage ${case})
  endforeach()
endforeach()
