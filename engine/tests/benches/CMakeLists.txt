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

# A module has a single executable, including all its direct comparison cases.
function(module_bench module)
  set(cases)
  set(declarations "")
  set(checks "")
  foreach(name IN LISTS ARGN)
    list(APPEND cases "${module}/${name}.cpp")
    string(APPEND declarations "int check_${name}();\n")
    string(APPEND checks "        {\"${module}/${name}\", check_${name}},\n")
  endforeach()
  set(driver "${CMAKE_CURRENT_BINARY_DIR}/${module}_main.cpp")
  configure_file(main.cpp.in "${driver}" @ONLY)
  add_executable(bench_${module} "${driver}" ${cases})
  target_link_libraries(bench_${module} PRIVATE wwf_runtime)
  add_custom_target(check_${module} COMMAND $<TARGET_FILE:bench_${module}> DEPENDS bench_${module} VERBATIM)
  add_dependencies(check_benches check_${module})
endfunction()

module_bench(arena_flashes camera_flash crowd_flash flash high_camera)
module_bench(attract_scenes attract_scene rotating_text button_wait)
module_bench(cabinet_input switch_queue coin_chutes cabinet_input)
module_bench(camera camera)
module_bench(channel_volume channel_volume)
module_bench(credit_screen credit_screen)
module_bench(crowd_animation crowd_anim spectator)
# Use the translated ATTRACT module with an ERRORLOG observation point in the benches that exercise it.
add_library(bench_errorlog OBJECT "${WWF_XLAT_DIR}/gsp_ATTRACT.c")
target_include_directories(bench_errorlog PRIVATE "${PROJECT_SOURCE_DIR}/src/machine")
target_compile_definitions(bench_errorlog PRIVATE WWF_BENCH_ERRORLOG)
target_sources(bench_cabinet_input PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
target_sources(bench_crowd_animation PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
module_bench(dcs_logo pixels source_pixels tables sequence)
module_bench(display interrupt lists frame)
module_bench(dirq switches frame)
module_bench(mproc nested_sleep lifecycle allocation removal play_timer dispatch main_loop)
target_sources(bench_mproc PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
module_bench(objects pool sprites palette score_scroll)
target_sources(bench_objects PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
module_bench(ladder_blocks block door layout close)
file(RELATIVE_PATH bench_images "${CMAKE_CURRENT_BINARY_DIR}" "${WWF_ORIG_DIR}/IMG")
target_compile_definitions(bench_ladder_blocks PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/ladder.state"
  COMMAND ${CMAKE_COMMAND} -E remove -f ladder.cmos
  COMMAND $<TARGET_FILE:wwf_engine> --no-natives --arcade-boot --headless 2751
          ${SCN_fight_INPUT} --cmos ladder.cmos --save-state 2750 ladder.state
  DEPENDS "${WWF_XLAT_DIR}/rom.bin" "${PROJECT_SOURCE_DIR}/src/machine/machine.cpp"
          "${PROJECT_SOURCE_DIR}/src/core_machine.cpp"
  VERBATIM)
add_custom_target(ladder_fixture DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/ladder.state")
target_compile_definitions(bench_mproc PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_attract_scenes ladder_fixture)
add_dependencies(check_mproc ladder_fixture)
add_dependencies(check_dirq ladder_fixture)
add_dependencies(check_cabinet_input ladder_fixture)
add_dependencies(check_ladder_blocks ladder_fixture)
add_dependencies(check_arena_flashes ladder_fixture)
add_dependencies(check_crowd_animation ladder_fixture)
module_bench(ladder_logos logo)
module_bench(ladder_scroll ladder lineup scroll temp_wrestler)
add_dependencies(check_ladder_scroll ladder_fixture)
module_bench(score_attract scroll sequence)
target_compile_definitions(bench_score_attract PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_score_attract ladder_fixture)
module_bench(palette allocation transfers lookup cycles cycle_process fade fade_process)
target_compile_definitions(bench_palette PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_palette ladder_fixture)
module_bench(high_scores pages)
add_dependencies(check_high_scores ladder_fixture)
module_bench(images ranges)
module_bench(leaves start_button held)
module_bench(match_choice two_choice)
module_bench(match_prompt box cursor palette_pair prompt)
add_dependencies(check_match_prompt ladder_fixture)
module_bench(climb exits)
add_dependencies(check_climb ladder_fixture)
module_bench(shadow_trail trail)
add_dependencies(check_shadow_trail ladder_fixture)
module_bench(pin_prompt message flash)
add_dependencies(check_pin_prompt ladder_fixture)
module_bench(award_options powerup_bars options)
add_dependencies(check_award_options ladder_fixture)
module_bench(lifebar depth meters)
add_dependencies(check_lifebar ladder_fixture)
module_bench(announcer_queue queue)
add_dependencies(check_announcer_queue ladder_fixture)
module_bench(particles motion particle_scripts salt stars bucket eyes animation_callbacks debris_emitter debris_fragment sweat_spray globs impacts)
add_dependencies(check_particles ladder_fixture)
module_bench(progress_screen chip dma effects line motion skirt spark)
add_dependencies(check_progress_screen ladder_fixture)
module_bench(screen_transition shuffle transition pixel_setup dissolve)
target_compile_definitions(bench_screen_transition PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_screen_transition ladder_fixture)
module_bench(select_clock countdown buyin)
add_dependencies(check_select_clock ladder_fixture)
module_bench(select_cursor cursor_input select_cursor portraits color_flash)
add_dependencies(check_select_cursor ladder_fixture)
module_bench(select_messages select_join select_blink)
add_dependencies(check_select_messages ladder_fixture)
module_bench(select_navigation select_navigation)
module_bench(selection_wait screen_wipe selection_wait)
target_compile_definitions(bench_credit_screen PRIVATE WWF_BENCH_IMAGES="${bench_images}")
target_compile_definitions(bench_selection_wait PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/selection.state"
  COMMAND ${CMAKE_COMMAND} -E remove -f selection.cmos
  COMMAND $<TARGET_FILE:wwf_engine> --no-natives --arcade-boot --headless 6414
          ${SCN_fight_2p_INPUT} --cmos selection.cmos --save-state 6413 selection.state
  DEPENDS "${WWF_XLAT_DIR}/rom.bin" "${PROJECT_SOURCE_DIR}/src/machine/machine.cpp"
          "${PROJECT_SOURCE_DIR}/src/core_machine.cpp"
  VERBATIM)
add_custom_target(selection_fixture DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/selection.state")
add_dependencies(check_selection_wait selection_fixture ladder_fixture)
add_dependencies(check_objects ladder_fixture)
add_dependencies(check_credit_screen ladder_fixture)
target_compile_definitions(bench_dcs_logo PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_dcs_logo ladder_fixture)
module_bench(text_render text_render)
