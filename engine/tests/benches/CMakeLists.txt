# Standalone comparisons use the runtime and translation of this build.
# The controls page: key and pad capture, the taken-from-its-old-action rule, saving and loading.
add_executable(bench_controls controls/controls.cpp ${PROJECT_SOURCE_DIR}/src/front_menu.cpp)
target_link_libraries(bench_controls PRIVATE wwf_runtime wwf_xgame wwf_execution_reference)
target_include_directories(bench_controls PRIVATE "${PROJECT_SOURCE_DIR}/src" "${CMAKE_BINARY_DIR}")
target_compile_definitions(bench_controls PRIVATE WWF_FRONT_MENU)
file(RELATIVE_PATH controls_gen "${CMAKE_CURRENT_BINARY_DIR}" "${WWF_GEN_DIR}")
file(RELATIVE_PATH controls_prog "${CMAKE_CURRENT_BINARY_DIR}" "${WWF_XLAT_DIR}")
file(RELATIVE_PATH controls_img "${CMAKE_CURRENT_BINARY_DIR}" "${WWF_ORIG_DIR}/IMG")
add_custom_target(check_controls
  COMMAND $<TARGET_FILE:bench_controls> "${controls_gen}" "${controls_prog}" "${controls_img}"
  DEPENDS bench_controls wwf_engine VERBATIM)

# The default keyboard layout without a settings file: the arcade's P1 G/H/J and V/B/N, P2 keypad.
add_executable(bench_keyboard_layout keyboard_layout.cpp ${PROJECT_SOURCE_DIR}/src/input.cpp)
target_include_directories(bench_keyboard_layout PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(bench_keyboard_layout PRIVATE SDL2::SDL2)
add_custom_target(check_keyboard_layout COMMAND $<TARGET_FILE:bench_keyboard_layout>
  DEPENDS bench_keyboard_layout VERBATIM)

add_executable(bench_initials_entry initials_entry/compare.cpp)
target_link_libraries(bench_initials_entry PRIVATE wwf_runtime wwf_xgame wwf_execution_reference)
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
# These combat rules can also be built and run without a machine or a player executable.
add_executable(bench_combat_rules wrestler_hit/rules.cpp)
target_include_directories(bench_combat_rules PRIVATE "${PROJECT_SOURCE_DIR}/src" "${CMAKE_BINARY_DIR}")
set_source_files_properties(wrestler_hit/rules.cpp PROPERTIES OBJECT_DEPENDS "${WWF_XLAT_DIR}/eq.h")
add_custom_target(check_combat_rules COMMAND $<TARGET_FILE:bench_combat_rules> DEPENDS bench_combat_rules VERBATIM)
add_custom_target(check_benches DEPENDS check_initials_entry check_keyboard_layout check_controls check_combat_rules)
if(MSVC AND CMAKE_GENERATOR STREQUAL "Ninja" AND CMAKE_EXPORT_COMPILE_COMMANDS)
  add_custom_target(check_player_linkage
    COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/../tools/player_linkage.py" "${CMAKE_BINARY_DIR}"
    DEPENDS wwf_engine wwf_game VERBATIM)
  add_custom_target(check_player_without_cpu
    COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/../tools/player_linkage.py" "${CMAKE_BINARY_DIR}" --require-no-cpu
    DEPENDS wwf_engine wwf_game VERBATIM)
  # Milestone 5 acceptance: no CPU core or native layer object, no gsp_* symbol. Stricter than
  # --require-no-cpu, which only sees the functions defined in cpu.cpp. The report lists what holds
  # each symbol (build/machine-dependencies.tsv).
  add_custom_target(check_player_without_machine
    COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/../tools/player_linkage.py" "${CMAKE_BINARY_DIR}" --require-no-machine
    DEPENDS wwf_engine wwf_game VERBATIM)
  # The standalone player against the reference: the same scenarios, the same game state every frame
  # (tools/game_check.py). The port's own start only; the arcade cold boot is not in the player yet.
  add_custom_target(check_game_player
    COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/../tools/game_check.py" --build "${CMAKE_BINARY_DIR}"
            --reference $<TARGET_FILE:wwf_engine> --player $<TARGET_FILE:wwf_game>
    DEPENDS wwf_engine wwf_game VERBATIM)
  add_custom_target(check_selection_boundary
    COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/../tools/autonomy/batch.py" "${CMAKE_BINARY_DIR}"
            --source engine/src/game/selection_wait.cpp --forbid-stack-registers
            --forbid-call resume_game_flow --forbid-call return_to_match_flow
            --forbid-call push_process_return --forbid-call restore_process_word
    DEPENDS wwf_game VERBATIM)
  add_custom_target(check_match_ending_boundary
    COMMAND ${Python3_EXECUTABLE} -B "${PROJECT_SOURCE_DIR}/../tools/autonomy/batch.py" "${CMAKE_BINARY_DIR}"
            --source engine/src/game/game_loop.cpp --source engine/src/game/match_results.cpp
            --source engine/src/game/celebration.cpp --source engine/src/game/champion_screen.cpp
            --source engine/src/game/special_screens.cpp
            --forbid-call resume_game_flow --forbid-call return_to_match_flow
    DEPENDS wwf_game VERBATIM)
  add_dependencies(check_benches check_player_linkage)
endif()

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
  target_link_libraries(bench_${module} PRIVATE wwf_runtime wwf_xgame wwf_execution_reference)
  add_custom_target(check_${module} COMMAND $<TARGET_FILE:bench_${module}> DEPENDS bench_${module} VERBATIM)
  add_dependencies(check_benches check_${module})
endfunction()

add_executable(bench_move_fields move_fields/compare.cpp move_fields/saved_calls.cpp)
target_link_libraries(bench_move_fields PRIVATE wwf_runtime wwf_xgame wwf_execution_reference)
add_executable(bench_move_exits move_fields/exits.cpp)
target_link_libraries(bench_move_exits PRIVATE wwf_runtime wwf_xgame wwf_execution_reference)
add_custom_target(check_move_fields
  COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/move_fields/check.py"
          "${WWF_XLAT_DIR}/moves.inc" $<TARGET_FILE:bench_move_fields> $<TARGET_FILE:bench_move_exits>
  DEPENDS bench_move_fields bench_move_exits VERBATIM)
add_dependencies(check_benches check_move_fields)

module_bench(arena_flashes shake shake_lifetime camera_flash crowd_flash flash high_camera)
module_bench(ram_access boundaries)
module_bench(attract_scenes attract_scene rotating_text button_wait special_screens)
module_bench(cabinet_input switch_queue coin_chutes cabinet_input)
module_bench(camera camera)
module_bench(game_loop round)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/match_loop.state"
    COMMAND ${CMAKE_COMMAND} -E rm -f match_loop.cmos
    COMMAND $<TARGET_FILE:wwf_engine> --no-natives --arcade-boot --headless 3601
            ${SCN_fight_INPUT} --cmos match_loop.cmos --save-state 3600 match_loop.state
    DEPENDS "${WWF_XLAT_DIR}/rom.bin" "${PROJECT_SOURCE_DIR}/src/machine/machine.cpp"
            "${PROJECT_SOURCE_DIR}/src/core_machine.cpp" "${PROJECT_SOURCE_DIR}/CMakeLists.txt"
    VERBATIM)
add_custom_target(match_loop_fixture DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/match_loop.state")
add_dependencies(check_game_loop match_loop_fixture)
module_bench(round_reset resets roster_storage)
add_dependencies(check_round_reset match_loop_fixture)
module_bench(collision overlap motion_storage)
module_bench(hold_combos sequences)
module_bench(roll_uppercut input)
module_bench(grab_toss input)
module_bench(coffin_finish input)
module_bench(choke_slide input)
module_bench(flip_slam input)
module_bench(swirl_kick input)
module_bench(taunt input)
module_bench(fast_walk input)
module_bench(hold_specials input)
module_bench(spirit_moves input)
module_bench(sliding_moves input)
module_bench(headhold_moves input)
module_bench(channel_volume sound_port channel_volume reset)
module_bench(cmos values power_on free_play_settings)
module_bench(cabinet_credits accounting)
module_bench(win_streak display)
target_sources(bench_win_streak PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
add_dependencies(check_win_streak ladder_fixture)

module_bench(credit_panel display)
target_sources(bench_credit_panel PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
add_dependencies(check_credit_panel ladder_fixture)
module_bench(sound_effects allocation animation voices lockup)
target_sources(bench_sound_effects PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
module_bench(sound_tick tune)
add_executable(bench_tune_standalone sound_tick/standalone.cpp ${WWF_STANDALONE_SOURCES})
target_link_libraries(bench_tune_standalone PRIVATE wwf_runtime wwf_execution_game)
add_custom_target(check_tune_standalone
  COMMAND $<TARGET_FILE:bench_tune_standalone>
  DEPENDS bench_tune_standalone VERBATIM)
add_dependencies(check_sound_tick check_tune_standalone)
module_bench(announcer_voice voice)
module_bench(credit_screen credit_screen)
module_bench(crowd_tracks commands sprites lifetime)
module_bench(crowd_animation combo_flash combo_lifetime crowd_anim spectator)
# Use the translated ATTRACT module with an ERRORLOG observation point in the benches that exercise it.
add_library(bench_errorlog OBJECT "${WWF_XLAT_DIR}/gsp_ATTRACT.c")
target_include_directories(bench_errorlog PRIVATE "${PROJECT_SOURCE_DIR}/src/machine")
target_compile_definitions(bench_errorlog PRIVATE WWF_BENCH_ERRORLOG)
target_sources(bench_move_fields PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
target_sources(bench_cabinet_input PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
target_sources(bench_crowd_animation PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
module_bench(dcs_logo pixels source_pixels tables sequence)
module_bench(display manual interrupt queue_storage lists frame beam_wait queue_boundary)
module_bench(dirq switches timing frame)
module_bench(drone script_positions command_table motion tick)
set_source_files_properties(drone/command_table.cpp PROPERTIES
  OBJECT_DEPENDS "${WWF_XLAT_DIR}/drone_scripts.inc;${WWF_XLAT_DIR}/drone_tables.inc")
module_bench(mproc pool_image lookup nested_sleep lifecycle allocation removal play_timer dispatch wakes main_loop)
target_sources(bench_mproc PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
module_bench(objects storage pool sprites palette score_scroll sprite_image)
target_sources(bench_objects PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
module_bench(ladder_blocks block door layout close)
file(RELATIVE_PATH bench_images "${CMAKE_CURRENT_BINARY_DIR}" "${WWF_ORIG_DIR}/IMG")
target_compile_definitions(bench_channel_volume PRIVATE WWF_BENCH_IMAGES="${bench_images}")
module_bench(free_play_boot ring_lines display_start process_lists startup_options startup_tasks attract_startup playable admission)
target_compile_definitions(bench_free_play_boot PRIVATE WWF_BENCH_IMAGES="${bench_images}")
# Use the player CLI with an empty module registry so any translated dispatch stops at its actual target.
add_executable(bench_free_play_no_modules "${PROJECT_SOURCE_DIR}/src/main.cpp" ${WWF_STANDALONE_SOURCES})
target_compile_definitions(bench_free_play_no_modules PRIVATE SDL_MAIN_HANDLED)
target_link_libraries(bench_free_play_no_modules PRIVATE wwf_runtime wwf_execution_game)
add_custom_target(check_free_play_no_modules
  COMMAND ${CMAKE_COMMAND} -DPLAYER=$<TARGET_FILE:wwf_engine> -DPROBE=$<TARGET_FILE:wwf_game>
          -P "${CMAKE_CURRENT_SOURCE_DIR}/free_play_boot/no_modules.cmake"
  DEPENDS wwf_engine wwf_game VERBATIM)
add_custom_target(check_match_outcomes_no_modules
  COMMAND ${CMAKE_COMMAND} -DPLAYER=$<TARGET_FILE:wwf_engine> -DPROBE=$<TARGET_FILE:wwf_game>
          -P "${CMAKE_CURRENT_SOURCE_DIR}/free_play_boot/match_outcomes.cmake"
  DEPENDS wwf_engine wwf_game VERBATIM)
add_custom_target(check_clock_timeout_no_modules
  COMMAND ${CMAKE_COMMAND} -DPLAYER=$<TARGET_FILE:wwf_engine> -DPROBE=$<TARGET_FILE:wwf_game>
          "-DTIMEOUT_INPUT=${SCN_clock_out_INPUT}" -DTIMEOUT_FRAMES=${SCN_clock_out_FRAMES}
          -P "${CMAKE_CURRENT_SOURCE_DIR}/free_play_boot/match_outcomes.cmake"
  DEPENDS wwf_engine wwf_game VERBATIM)
add_custom_target(check_attract_no_modules
  COMMAND ${CMAKE_COMMAND} -DPLAYER=$<TARGET_FILE:wwf_engine> -DPROBE=$<TARGET_FILE:wwf_game>
          -P "${CMAKE_CURRENT_SOURCE_DIR}/free_play_boot/attract_cycles.cmake"
  DEPENDS wwf_engine wwf_game VERBATIM)
add_custom_target(check_panel_snapshots
  COMMAND ${CMAKE_COMMAND} -DPLAYER=$<TARGET_FILE:wwf_engine> -DPROBE=$<TARGET_FILE:wwf_game>
          -P "${CMAKE_CURRENT_SOURCE_DIR}/free_play_boot/panels.cmake"
  DEPENDS wwf_engine wwf_game VERBATIM)
add_custom_target(check_championship_no_modules
  COMMAND ${CMAKE_COMMAND} -DPLAYER=$<TARGET_FILE:wwf_engine> -DPROBE=$<TARGET_FILE:wwf_game>
          -DCHAMPIONSHIP=ON -P "${CMAKE_CURRENT_SOURCE_DIR}/free_play_boot/match_outcomes.cmake"
  DEPENDS wwf_engine wwf_game VERBATIM)
add_subdirectory(indirect_routes)

# Reuse the championship controller route, then enter a score and reopen each side's own CMOS.
function(add_record_and_screens_bench)
  include("${CMAKE_CURRENT_SOURCE_DIR}/free_play_boot/championship.cmake")
  add_custom_target(check_record_and_screens_no_modules
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/free_play_boot/record_and_screens.py"
            $<TARGET_FILE:wwf_engine> $<TARGET_FILE:wwf_game> "${WWF_XLAT_DIR}/symbols.txt" ${input}
    DEPENDS wwf_engine wwf_game VERBATIM)
endfunction()
add_record_and_screens_bench()
add_dependencies(check_benches check_record_and_screens_no_modules)
add_dependencies(check_benches check_free_play_no_modules check_match_outcomes_no_modules check_championship_no_modules)
add_dependencies(check_benches check_clock_timeout_no_modules)
add_dependencies(check_benches check_attract_no_modules)
target_compile_definitions(bench_cmos PRIVATE WWF_BENCH_IMAGES="${bench_images}")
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
add_dependencies(check_sound_effects ladder_fixture)
add_dependencies(check_crowd_tracks ladder_fixture)
target_compile_definitions(bench_crowd_tracks PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_dirq ladder_fixture)
add_dependencies(check_cabinet_input ladder_fixture)
add_dependencies(check_ladder_blocks ladder_fixture)
target_sources(bench_arena_flashes PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
target_compile_definitions(bench_arena_flashes PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_arena_flashes ladder_fixture)
target_compile_definitions(bench_crowd_animation PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_crowd_animation ladder_fixture)
module_bench(ladder_logos match_type logo)
module_bench(ladder_scroll ladder lineup scroll temp_wrestler)
add_dependencies(check_ladder_scroll ladder_fixture)
module_bench(score_attract scroll sequence)
target_compile_definitions(bench_score_attract PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_score_attract ladder_fixture)
module_bench(palette allocation transfers storage lookup cycles cycle_process fade fade_process)
target_compile_definitions(bench_palette PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_palette ladder_fixture)
add_executable(bench_palette_reference palette/standalone.cpp palette/allocation.cpp)
target_compile_definitions(bench_palette_reference PRIVATE WWF_PALETTE_REFERENCE WWF_BENCH_IMAGES="${bench_images}")
target_link_libraries(bench_palette_reference PRIVATE wwf_runtime wwf_xgame wwf_execution_reference)
add_executable(bench_palette_native palette/standalone.cpp palette/allocation.cpp ${WWF_STANDALONE_SOURCES})
target_compile_definitions(bench_palette_native PRIVATE WWF_BENCH_IMAGES="${bench_images}")
target_link_libraries(bench_palette_native PRIVATE wwf_runtime wwf_execution_game)
add_custom_target(check_palette_standalone
  COMMAND $<TARGET_FILE:bench_palette_reference> COMMAND $<TARGET_FILE:bench_palette_native>
  DEPENDS bench_palette_reference bench_palette_native ladder_fixture VERBATIM)
add_dependencies(check_palette check_palette_standalone)
module_bench(high_scores pages validation tables)
add_dependencies(check_high_scores ladder_fixture)
module_bench(images change chance ranges)
target_sources(bench_images PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
module_bench(leaves integer_math decimal toss_distance throw_status durations hit_check teammates start_button held ring_lines facing switch_reading attach ground)
module_bench(match_timer crowd timing)
add_dependencies(check_match_timer ladder_fixture)
module_bench(match_choice two_choice)
module_bench(match_prompt box cursor palette_pair prompt)
add_dependencies(check_match_prompt ladder_fixture)
module_bench(celebration paths)
target_compile_definitions(bench_celebration PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_celebration match_loop_fixture)
module_bench(champion_screen paths)
target_compile_definitions(bench_champion_screen PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_champion_screen match_loop_fixture)
module_bench(match_flow paths)
target_compile_definitions(bench_match_flow PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_match_flow match_loop_fixture)
module_bench(match_results results)
target_compile_definitions(bench_match_results PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_match_results ladder_fixture match_loop_fixture)
module_bench(match_setup lineups)
target_compile_definitions(bench_match_setup PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_match_setup ladder_fixture)
module_bench(match_roster roster)
target_sources(bench_match_roster PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
add_dependencies(check_match_roster ladder_fixture)
module_bench(climb exits)
add_dependencies(check_climb ladder_fixture)
module_bench(walk movement)
add_dependencies(check_walk ladder_fixture)
target_sources(bench_walk PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
module_bench(shadow_trail trail)
add_dependencies(check_shadow_trail ladder_fixture)
module_bench(pin_prompt message flash eligibility)
add_dependencies(check_pin_prompt ladder_fixture)
module_bench(award_options announcement match_lifetime rounds round_lifetime slide_parts slide_lifetime title_color title_lifetime run_start powerup_bars options)
target_sources(bench_award_options PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
target_compile_definitions(bench_award_options PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_award_options ladder_fixture)
module_bench(lifebar timeout_winner clock_helpers warning warning_lifetime comeback roster health depth meters combo)
module_bench(getup_meter stages lifetime)
add_dependencies(check_getup_meter ladder_fixture)
target_sources(bench_getup_meter PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
target_compile_definitions(bench_getup_meter PRIVATE WWF_BENCH_IMAGES="${bench_images}")

module_bench(animation_checks conditions toss_facing)
module_bench(rare_animation state motion)
module_bench(animation_routes spinslam callback_sounds sound_family particle_family fighter_start effect_children slide_motion leap_motion velocity_commands)
add_dependencies(check_animation_routes ladder_fixture)
add_executable(bench_fighter_animation_standalone animation_routes/standalone.cpp ${WWF_STANDALONE_SOURCES})
target_link_libraries(bench_fighter_animation_standalone PRIVATE wwf_runtime wwf_execution_game)
set_source_files_properties(animation_routes/standalone.cpp PROPERTIES
  OBJECT_DEPENDS "${WWF_XLAT_DIR}/fighter_animation.inc")
add_custom_target(check_fighter_animation_standalone
  COMMAND $<TARGET_FILE:bench_fighter_animation_standalone>
  DEPENDS bench_fighter_animation_standalone VERBATIM)
add_dependencies(check_animation_routes check_fighter_animation_standalone)
add_custom_target(check_fighter_waits
  COMMAND $<TARGET_FILE:bench_fighter_animation_standalone> fighter-waits
  DEPENDS bench_fighter_animation_standalone ladder_fixture VERBATIM)
add_dependencies(check_climb check_fighter_waits)
target_sources(bench_fighter_animation_standalone PRIVATE drone/command_table.cpp)
add_custom_target(check_drone_scripts_no_modules
  COMMAND $<TARGET_FILE:bench_fighter_animation_standalone> drone
  DEPENDS bench_fighter_animation_standalone VERBATIM)
add_dependencies(check_drone check_drone_scripts_no_modules)
target_sources(bench_fighter_animation_standalone PRIVATE crowd_tracks/commands.cpp crowd_animation/standalone.cpp)
set_source_files_properties(crowd_tracks/commands.cpp crowd_animation/standalone.cpp
  PROPERTIES OBJECT_DEPENDS "${WWF_XLAT_DIR}/crowd_animation.inc")
add_custom_target(check_crowd_animation_standalone
  COMMAND $<TARGET_FILE:bench_fighter_animation_standalone> crowd
  DEPENDS bench_fighter_animation_standalone VERBATIM)
add_custom_target(check_crowd_continuations
  COMMAND $<TARGET_FILE:bench_fighter_animation_standalone> crowd-continuations
  DEPENDS bench_fighter_animation_standalone VERBATIM)
target_sources(bench_animation_routes PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
target_sources(bench_rare_animation PRIVATE $<TARGET_OBJECTS:bench_errorlog>)

module_bench(secret_actions actions)
target_sources(bench_secret_actions PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
module_bench(powerup_codes codes players)
add_dependencies(check_powerup_codes ladder_fixture)
target_compile_definitions(bench_powerup_codes PRIVATE WWF_BENCH_IMAGES="${bench_images}")
module_bench(charge_moves release duration)
add_dependencies(check_charge_moves ladder_fixture)
target_compile_definitions(bench_charge_moves PRIVATE WWF_BENCH_IMAGES="${bench_images}")

module_bench(wrestler_bounds attached arena saved_grapple saved_animation)
target_compile_definitions(bench_wrestler_bounds PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_wrestler_bounds match_loop_fixture)
module_bench(wrestler physics controls)

module_bench(ring_out landing scheduler)
target_compile_definitions(bench_ring_out PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_ring_out match_loop_fixture)
module_bench(running_contact separation rules roster_order)
module_bench(reactions dead_or_dying)
module_bench(wrestler_hit resolution)
# Observe the partner links on entry to the original REACT1 cleanup and reactions, and on both machines at the
# WRESTLE2's ditch_getup_meter. COLLIS supplies the reference observation before collision is disabled.
add_library(bench_react1 OBJECT "${WWF_XLAT_DIR}/gsp_REACT1.c" "${WWF_XLAT_DIR}/gsp_COLLIS.c"
            "${WWF_XLAT_DIR}/gsp_WRESTLE2.c" "${WWF_XLAT_DIR}/gsp_GETUP.c")
target_include_directories(bench_react1 PRIVATE "${PROJECT_SOURCE_DIR}/src/machine")
target_compile_definitions(bench_react1 PRIVATE GSP_TRACE)
target_sources(bench_wrestler_hit PRIVATE $<TARGET_OBJECTS:bench_react1>)

module_bench(wrestler_sprites layout)
target_sources(bench_wrestler_sprites PRIVATE $<TARGET_OBJECTS:bench_errorlog>)

module_bench(ropes frames commands bank lifetime)
add_dependencies(check_ropes ladder_fixture)
target_compile_definitions(bench_ropes PRIVATE WWF_BENCH_IMAGES="${bench_images}")
target_sources(bench_ropes PRIVATE $<TARGET_OBJECTS:bench_errorlog>)

module_bench(background blocks sprites scene)
add_dependencies(check_background ladder_fixture)
target_sources(bench_background PRIVATE $<TARGET_OBJECTS:bench_errorlog>)

module_bench(hold_reversal buttons)
add_dependencies(check_hold_reversal ladder_fixture)

module_bench(award_icons registers totals layout counters)
add_dependencies(check_award_icons ladder_fixture)

module_bench(getup_control transfer timing)
add_dependencies(check_getup_control ladder_fixture)

module_bench(meter_process ticks lifetime)
add_dependencies(check_meter_process ladder_fixture)
target_sources(bench_meter_process PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
target_compile_definitions(bench_meter_process PRIVATE WWF_BENCH_IMAGES="${bench_images}")

module_bench(bonus_message slides lifetime)
add_dependencies(check_bonus_message ladder_fixture)
target_sources(bench_bonus_message PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
target_compile_definitions(bench_bonus_message PRIVATE WWF_BENCH_IMAGES="${bench_images}")
module_bench(meter_display rewire health)
add_dependencies(check_meter_display ladder_fixture)
target_sources(bench_meter_display PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
module_bench(meter_watch modes)
add_dependencies(check_meter_watch ladder_fixture)
module_bench(mat_sounds samples)
add_dependencies(check_mat_sounds ladder_fixture)
target_sources(bench_lifebar PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
target_compile_definitions(bench_lifebar PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_lifebar ladder_fixture)
add_dependencies(check_move_fields ladder_fixture)
module_bench(announcer_queue reset enqueue rope_comments crowd_marker crowd_response queue)
target_compile_definitions(bench_announcer_queue PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_announcer_queue ladder_fixture)
module_bench(particles motion particle_scripts salt stars bucket eyes animation_callbacks debris_emitter debris_fragment sweat_spray globs impacts emitters direct_lifecycle)
add_dependencies(check_particles ladder_fixture)
target_sources(bench_fighter_animation_standalone PRIVATE particles/standalone_scripts.cpp particles/particle_scripts.cpp)
set_source_files_properties(particles/standalone_scripts.cpp particles/particle_scripts.cpp PROPERTIES
  OBJECT_DEPENDS "${WWF_XLAT_DIR}/particle_animation.inc")
add_custom_target(check_particle_animation_standalone
  COMMAND $<TARGET_FILE:bench_fighter_animation_standalone> particles
  DEPENDS bench_fighter_animation_standalone ladder_fixture VERBATIM)
add_dependencies(check_particles check_particle_animation_standalone)
add_custom_target(check_particle_task_resume_no_modules
  COMMAND ${CMAKE_COMMAND} -DREFERENCE=$<TARGET_FILE:wwf_engine> -DPLAYER=$<TARGET_FILE:wwf_game>
          -P "${CMAKE_CURRENT_SOURCE_DIR}/particles/active_tasks.cmake"
  DEPENDS wwf_engine wwf_game check_particles VERBATIM)
add_dependencies(check_benches check_particle_task_resume_no_modules)
add_custom_target(check_object_animation_tasks
  COMMAND ${CMAKE_COMMAND} "-DREFERENCE=$<TARGET_FILE:wwf_engine>" "-DPLAYER=$<TARGET_FILE:wwf_game>"
          "-DINPUT=${SCN_bozo_mash_INPUT}" -P "${CMAKE_CURRENT_SOURCE_DIR}/particles/doink_tasks.cmake"
  DEPENDS wwf_engine wwf_game VERBATIM)
add_dependencies(check_benches check_object_animation_tasks)
module_bench(progress_screen chip dma effects line motion skirt spark)
add_dependencies(check_progress_screen ladder_fixture)
module_bench(screen_transition shuffle transition pixel_setup dissolve)
target_compile_definitions(bench_screen_transition PRIVATE WWF_BENCH_IMAGES="${bench_images}")
add_dependencies(check_screen_transition ladder_fixture)
add_executable(bench_screen_effects_reference
  screen_transition/effects.cpp progress_screen/overlay_commands.cpp dcs_logo/standalone_tables.cpp
  attract_scenes/standalone_wait.cpp award_options/standalone_motion.cpp lifebar/combat_messages.cpp)
target_compile_definitions(bench_screen_effects_reference PRIVATE WWF_SCREEN_EFFECTS_REFERENCE WWF_BENCH_IMAGES="${bench_images}")
target_link_libraries(bench_screen_effects_reference PRIVATE wwf_runtime wwf_xgame wwf_execution_reference)
add_executable(bench_screen_effects_native
  screen_transition/effects.cpp progress_screen/overlay_commands.cpp dcs_logo/standalone_tables.cpp
  attract_scenes/standalone_wait.cpp award_options/standalone_motion.cpp lifebar/combat_messages.cpp ${WWF_STANDALONE_SOURCES})
target_compile_definitions(bench_screen_effects_native PRIVATE WWF_BENCH_IMAGES="${bench_images}")
target_link_libraries(bench_screen_effects_native PRIVATE wwf_runtime wwf_execution_game)
add_custom_target(check_screen_effects_standalone
  COMMAND $<TARGET_FILE:bench_screen_effects_reference>
  COMMAND $<TARGET_FILE:bench_screen_effects_native>
  COMMAND $<TARGET_FILE:bench_screen_effects_reference> resume
  DEPENDS bench_screen_effects_reference bench_screen_effects_native ladder_fixture VERBATIM)
add_dependencies(check_screen_transition check_screen_effects_standalone check_panel_snapshots)
module_bench(select_clock countdown buyin)
add_dependencies(check_select_clock ladder_fixture)
module_bench(select_cursor cursor_input select_cursor portraits color_flash name_image)
target_sources(bench_select_cursor PRIVATE $<TARGET_OBJECTS:bench_errorlog>)
add_dependencies(check_select_cursor ladder_fixture)
module_bench(select_messages select_join select_blink)
module_bench(select_misc times)
add_dependencies(check_select_misc ladder_fixture)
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
add_dependencies(check_attract_scenes ladder_fixture)
add_dependencies(check_dcs_logo ladder_fixture)
module_bench(text_render text_render)

include(anim_coverage/matches.cmake)

add_custom_target(check_match_audio DEPENDS
  check_sound_effects check_announcer_voice check_announcer_queue check_sound_tick
  check_channel_volume check_mat_sounds check_animation_routes check_clock_timeout_no_modules)
