# A separate coverage pass exercises each selectable wrestler with deterministic cabinet input.
add_executable(bench_anim_coverage anim_coverage/matches.cpp)
target_link_libraries(bench_anim_coverage PRIVATE wwf_runtime wwf_xgame wwf_execution_reference)
file(RELATIVE_PATH bench_combos "${CMAKE_CURRENT_BINARY_DIR}" "${COMBOS}")
target_compile_definitions(bench_anim_coverage PRIVATE WWF_BENCH_IMAGES="${bench_images}" WWF_BENCH_COMBOS="${bench_combos}")
add_custom_target(check_anim_coverage
  COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_LIST_DIR}/summary.cmake" VERBATIM)
# Replay the same roster in free play with the game-code module table absent on the comparison side.
foreach(side reference native)
  add_executable(bench_roster_${side} free_play_boot/roster.cpp)
  target_link_libraries(bench_roster_${side} PRIVATE wwf_runtime)
  target_compile_definitions(bench_roster_${side} PRIVATE WWF_BENCH_IMAGES="${bench_images}" WWF_BENCH_COMBOS="${bench_combos}")
endforeach()
target_link_libraries(bench_roster_reference PRIVATE wwf_xgame wwf_execution_reference)
target_sources(bench_roster_native PRIVATE ${WWF_STANDALONE_SOURCES})
target_link_libraries(bench_roster_native PRIVATE wwf_execution_game)
target_compile_definitions(bench_roster_reference PRIVATE WWF_ROSTER_REFERENCE)
add_custom_target(check_roster_no_modules)
add_dependencies(check_benches check_roster_no_modules)

set(coverage_roster BRET RAZOR TAKER YOKO SHAWN BAM DOINK ADAM LEX)
foreach(fighter DOINK RAZOR TAKER YOKO SHAWN BAM BRET LEX)
  list(FIND coverage_roster "${fighter}" wrestler)
  set(free_pick)
  foreach(press IN LISTS PICK_${fighter})
    if(press MATCHES "^([0-9]+)(,.*)$")
      math(EXPR frame "${CMAKE_MATCH_1} - 1650")
      list(APPEND free_pick "${frame}${CMAKE_MATCH_2}")
    endif()
  endforeach()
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

    set(buttons 300,5,start1 ${free_pick} 720,5,punch1 870,5,punch1 1150,5,punch1)
    if(NOT mode STREQUAL "solo")
      list(APPEND buttons 340,5,start2 680,5,right2 730,5,punch2 880,5,punch2 1170,5,punch2)
    endif()
    if(mode STREQUAL "rumble")
      list(APPEND buttons 800,5,down1 810,5,down2)
    endif()
    set(case roster_${fighter}_${mode})
    add_custom_target(${case}
      COMMAND $<TARGET_FILE:bench_roster_reference> ${fighter} ${wrestler} ${mode} ${buttons}
      COMMAND $<TARGET_FILE:bench_roster_native> ${fighter} ${wrestler} ${mode} ${buttons}
      DEPENDS bench_roster_reference bench_roster_native VERBATIM)
    add_dependencies(check_roster_no_modules ${case})
  endforeach()
endforeach()
