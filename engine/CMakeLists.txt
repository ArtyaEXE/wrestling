cmake_minimum_required(VERSION 3.18)
project(wwf_engine C CXX)

# MSVC prints its /showIncludes lines as UTF-8 in the IDE's language. cmake's configure-time probe reads them with the
# console code page, so for a localized MSVC it records a double-encoded prefix at the top of Ninja's rules.ninja;
# Ninja then compares the compiler's lines with that prefix, matches none and stores every object with "#deps 0" - a
# changed header rebuilds nothing. Probe the compiler once more without decoding (its output is already UTF-8) and pin
# the prefix the depfile parser actually compares. Check with "ninja -t deps <object>": gsp.h must be listed.
if(CMAKE_GENERATOR MATCHES "Ninja" AND CMAKE_C_COMPILER_ID MATCHES "MSVC|Clang")
  set(_includes_prefix_dir "${CMAKE_BINARY_DIR}/CMakeFiles/ShowIncludes")
  file(MAKE_DIRECTORY "${_includes_prefix_dir}")
  file(WRITE "${_includes_prefix_dir}/prefix.c" "#include <stdint.h>\nint main(){ return 0; }\n")
  execute_process(COMMAND "${CMAKE_C_COMPILER}" /nologo /showIncludes /c prefix.c
                  WORKING_DIRECTORY "${_includes_prefix_dir}"
                  OUTPUT_VARIABLE _includes_prefix OUTPUT_STRIP_TRAILING_WHITESPACE
                  ERROR_QUIET RESULT_VARIABLE _includes_prefix_result
                  ENCODING NONE)
  if(_includes_prefix_result EQUAL 0 AND "${_includes_prefix}" MATCHES
     "(^|\n)([^:\n][^:\n]+:[^:\n]*[^: \n][^: \n]:?[ \t]+)([A-Za-z]:\\\\|\\./|\\.\\\\)")
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_2}" CACHE STRING "the compiler's /showIncludes prefix" FORCE)
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_MATCH_2}")
  endif()
endif()

# Our engine. The game code is our translator's (tools/xlat: the original source assembled as the real assembler laid
# it out, then translated to C) on the engine's own machine (src/machine, src/core_machine.cpp); docs/TRANSLATOR.md.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()


# Routines our native code may take over: their entries get GSP_NATIVE (src/native, native/natives.txt).
set(WWF_NATIVES_FILE ${CMAKE_CURRENT_SOURCE_DIR}/native/natives.txt CACHE FILEPATH "" FORCE)
# Translation and the registration check must use the same manifest for this build.
configure_file("${WWF_NATIVES_FILE}" "${CMAKE_CURRENT_BINARY_DIR}/natives.txt" COPYONLY)
# The original source; our own edits of it (crash fixes only): tools/xlat/fixes.txt.
set(WWF_ORIG_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/orig)
set(WWF_GEN_DIR ${CMAKE_BINARY_DIR}/xlat/gen)   # our image tables (tools/xlat/ximg.py)
set(WWF_EXTRAS ${CMAKE_CURRENT_SOURCE_DIR}/../tools/xlat/fixes.txt)

find_package(SDL2 CONFIG REQUIRED)
find_package(Python3 COMPONENTS Interpreter REQUIRED)  # -DSDL2_DIR=<SDL2 package>/cmake
# Our translator (tools/xlat, docs/TRANSLATOR.md): the game code (src/machine/cpu/gsp.h is its contract).
if(TRUE)
  set(WWF_XLAT_DIR ${CMAKE_BINARY_DIR}/xlat)
  file(GLOB WWF_XLAT_TOOLS ${CMAKE_CURRENT_SOURCE_DIR}/../tools/xlat/x*.py)
  set(WWF_XLAT_ARGS --orig ${WWF_ORIG_DIR} --gen ${WWF_GEN_DIR} --extras ${WWF_EXTRAS}
      --natives ${CMAKE_CURRENT_BINARY_DIR}/natives.txt --out ${WWF_XLAT_DIR})
  if(TRUE)
    # the image tables first (the translator assembles them); at configure time, and again when ximg.py changes
    set(WWF_XIMG_ARGS --orig ${WWF_ORIG_DIR} --out ${WWF_GEN_DIR})
    if(NOT EXISTS ${WWF_GEN_DIR}/imgrom.txt)
      execute_process(COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/xlat/ximg.py ${WWF_XIMG_ARGS}
                      RESULT_VARIABLE ir)
      if(NOT ir EQUAL 0)
        message(FATAL_ERROR "tools/xlat/ximg.py failed")
      endif()
    endif()
    add_custom_command(OUTPUT ${WWF_GEN_DIR}/imgrom.txt
      COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/xlat/ximg.py ${WWF_XIMG_ARGS}
      DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../tools/xlat/ximg.py COMMENT "Image tables (tools/xlat/ximg.py)")
  endif()
  if(NOT EXISTS ${WWF_XLAT_DIR}/modules.cmake)
    execute_process(COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/xlat/xgen.py ${WWF_XLAT_ARGS}
                    RESULT_VARIABLE xr)
    if(NOT xr EQUAL 0)
      message(FATAL_ERROR "tools/xlat/xgen.py failed")
    endif()
  endif()
  include(${WWF_XLAT_DIR}/modules.cmake)
  add_custom_command(OUTPUT ${WWF_XLAT_SOURCES} ${WWF_XLAT_DIR}/eq.h ${WWF_XLAT_DIR}/moves.inc
    ${WWF_XLAT_DIR}/fighter_animation.inc ${WWF_XLAT_DIR}/particle_animation.inc ${WWF_XLAT_DIR}/crowd_animation.inc
    ${WWF_XLAT_DIR}/error_log.inc ${WWF_XLAT_DIR}/drone_scripts.inc ${WWF_XLAT_DIR}/drone_tables.inc
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/xlat/xgen.py ${WWF_XLAT_ARGS}
    DEPENDS ${WWF_XLAT_TOOLS} ${WWF_NATIVES_FILE} ${WWF_EXTRAS} ${WWF_GEN_DIR}/imgrom.txt
    COMMENT "Translating the original source (tools/xlat)")
  # strikes.cpp includes the generated moves.inc: rebuilt after xgen, in the same build
  set_source_files_properties(src/game/strikes.cpp PROPERTIES OBJECT_DEPENDS ${WWF_XLAT_DIR}/moves.inc)
  set_source_files_properties(src/game/anim.cpp src/machine/player_animation_legacy.cpp
    PROPERTIES OBJECT_DEPENDS ${WWF_XLAT_DIR}/fighter_animation.inc)
  set_property(SOURCE src/game/particle_animation.cpp src/machine/player_animation_legacy.cpp
    APPEND PROPERTY OBJECT_DEPENDS ${WWF_XLAT_DIR}/particle_animation.inc)
  set_property(SOURCE src/game/crowd_tracks.cpp src/game/crowd_animation.cpp src/game/progress_effects.cpp src/machine/player_animation_legacy.cpp
    APPEND PROPERTY OBJECT_DEPENDS ${WWF_XLAT_DIR}/crowd_animation.inc)
  set_source_files_properties(src/machine/player_error_log.cpp PROPERTIES OBJECT_DEPENDS ${WWF_XLAT_DIR}/error_log.inc)
  set_source_files_properties(src/machine/player_drone_script.cpp PROPERTIES
    OBJECT_DEPENDS "${WWF_XLAT_DIR}/drone_scripts.inc;${WWF_XLAT_DIR}/drone_tables.inc")
  if(TRUE)
    # Generated C and the C++ runtime share the entire gsp_t layout.
    set_property(SOURCE ${WWF_XLAT_SOURCES} APPEND PROPERTY OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/machine/cpu/gsp.h")
    add_library(wwf_xgame STATIC ${WWF_XLAT_SOURCES}
      src/machine/reference_arithmetic.cpp src/machine/reference_collision.cpp src/machine/reference_bounds.cpp
      src/machine/reference_ropes.cpp src/machine/reference_rope_bank.cpp
      src/machine/reference_rope_animation.cpp src/machine/reference_climb.cpp src/machine/reference_walk.cpp
      src/machine/reference_move_dispatch.cpp src/machine/reference_drone_script.cpp
      src/machine/reference_animation_checks.cpp src/machine/reference_life_data.cpp
      src/machine/reference_match_clock.cpp src/machine/reference_lifebar_depth.cpp
      src/machine/reference_screen_shake.cpp src/machine/reference_arena_flashes.cpp src/machine/reference_particle_eyes.cpp
      src/machine/reference_palette_fade.cpp src/machine/reference_palette_cycles.cpp src/machine/reference_palette_transfer.cpp
      src/machine/reference_palette_allocate.cpp src/machine/reference_palette_slots.cpp src/machine/reference_skirts.cpp
      src/machine/reference_pixel_dissolve.cpp src/machine/reference_screen_scale.cpp
      src/machine/reference_progress_overlay.cpp src/machine/reference_dcs_logo.cpp src/machine/reference_button_wait.cpp
      src/machine/reference_match_title.cpp src/machine/reference_match_announcement.cpp
      src/machine/reference_award_options.cpp src/machine/reference_message_motion.cpp
      src/machine/reference_award_bars.cpp src/machine/reference_bonus_message.cpp
      src/machine/reference_combat_messages.cpp src/machine/reference_tune_legacy.cpp
      src/machine/reference_animation_legacy.cpp src/machine/reference_error_log.cpp)
    target_include_directories(wwf_xgame PUBLIC src/machine PRIVATE src "${CMAKE_BINARY_DIR}")
    set_source_files_properties(src/machine/reference_bounds.cpp src/machine/reference_ropes.cpp
      src/machine/reference_animation_checks.cpp src/machine/reference_life_data.cpp
      src/machine/reference_match_clock.cpp src/machine/reference_lifebar_depth.cpp
      src/machine/reference_screen_shake.cpp src/machine/reference_arena_flashes.cpp src/machine/reference_particle_eyes.cpp
      src/machine/reference_palette_fade.cpp src/machine/reference_palette_cycles.cpp src/machine/reference_palette_transfer.cpp
      src/machine/reference_palette_allocate.cpp src/machine/reference_palette_slots.cpp src/machine/reference_skirts.cpp
      src/machine/reference_pixel_dissolve.cpp src/machine/reference_screen_scale.cpp
      src/machine/reference_progress_overlay.cpp src/machine/reference_dcs_logo.cpp src/machine/reference_button_wait.cpp
      src/machine/reference_match_title.cpp src/machine/reference_match_announcement.cpp
      src/machine/reference_award_options.cpp src/machine/reference_message_motion.cpp
      src/machine/reference_award_bars.cpp src/machine/reference_bonus_message.cpp
      src/machine/reference_combat_messages.cpp
      src/machine/reference_rope_bank.cpp src/machine/reference_rope_animation.cpp src/machine/reference_climb.cpp src/machine/reference_walk.cpp
      PROPERTIES OBJECT_DEPENDS "${WWF_XLAT_DIR}/eq.h")
    if(MSVC)
      target_compile_options(wwf_xgame PRIVATE /wd4102 /wd4065)
    endif()
  endif()
endif()

set(WWF_RUNTIME_SOURCES
  src/core_machine.cpp
  src/game/game_ram.cpp
  src/game/board.cpp
  src/game/state_bind.cpp
  src/game/state_io.cpp
  src/game/boot.cpp
  src/game/frame.cpp
  src/game/ram_access.cpp
  src/game/state_access.cpp
  src/game/display_state.cpp
  src/game/presentation_state.cpp
  src/game/io_access.cpp
  src/game/vector_table.cpp
  src/game/vram.cpp
  src/game/native_entries.cpp
  src/machine/cpu.cpp
  src/machine/machine.cpp
  src/cmos_settings.cpp
  src/input.cpp
  src/renderer.cpp
  src/script.cpp
  src/video/blitter.cpp
  src/video/screen.cpp
  src/machine/images.cpp
  src/audio/player.cpp
  src/game/native_registry.cpp
  src/game/health.cpp
  src/game/wrestler_hit.cpp
  src/game/reactions.cpp
    src/game/reaction_animations.cpp
  src/game/lifebar_messages.cpp
  src/game/lifebar_sparkles.cpp
  src/game/award_dufus.cpp
  src/game/lifebar_round_end.cpp
  src/game/sequence_handlers.cpp
  src/game/wrestler_sprites.cpp
  src/game/charge_moves.cpp
  src/game/powerup_codes.cpp
  src/game/lockup.cpp
  src/game/sound_effects.cpp
  src/game/award_icons.cpp
  src/game/award_totals.cpp
  src/game/award_display_data.cpp
  src/game/holds.cpp
  src/game/crowd_tracks.cpp
  src/game/background.cpp
  src/game/rope_process.cpp
  src/game/rope_commands.cpp
  src/game/ropes.cpp
  src/game/background_scene.cpp
  src/game/meter_process.cpp
  src/game/getup_control.cpp
  src/game/getup_meter.cpp
  src/game/game_loop.cpp
  src/game/display.cpp
  src/game/objects.cpp
  src/game/mproc.cpp
  src/game/dirq.cpp
  src/game/screen_shake.cpp
  src/game/waits.cpp
  src/game/cabinet_credits.cpp
  src/game/credit_panel.cpp
  src/game/win_streak.cpp
  src/game/cmos.cpp
  src/game/hold_combos.cpp
  src/game/headhold_moves.cpp
  src/game/sliding_moves.cpp
  src/game/spirit_moves.cpp
  src/game/hold_specials.cpp
  src/game/fast_walk.cpp
  src/game/taunt.cpp
  src/game/swirl_kick.cpp
  src/game/flip_slam.cpp
  src/game/choke_slide.cpp
  src/game/coffin_finish.cpp
  src/game/grab_toss.cpp
  src/game/roll_uppercut.cpp
  src/game/meter_watch.cpp
  src/game/meter_display.cpp
  src/game/match_timer.cpp
  src/game/wrestler.cpp
  src/game/confine.cpp
  src/game/ring_out.cpp
  src/game/fighter_motion.cpp
  src/game/collision.cpp
  src/game/hits.cpp
  src/game/animation_motion.cpp
  src/game/animation_checks.cpp
  src/game/anim.cpp
  src/game/drone.cpp
  src/game/moves.cpp
  src/game/strikes.cpp
  src/game/leaves.cpp
  src/game/walk.cpp
  src/game/pins.cpp
  src/game/images.cpp
  src/game/round_reset.cpp
  src/game/match_setup.cpp
  src/game/match_results.cpp
  src/game/match_flow.cpp
  src/game/celebration.cpp
  src/game/champion_screen.cpp
  src/game/match_roster.cpp
  src/game/climb.cpp
  src/game/camera.cpp
  src/game/ladder_blocks.cpp
  src/game/ladder_match.cpp
  src/game/ladder_logos.cpp
  src/game/crowd_animation.cpp
  src/game/arena_flashes.cpp
  src/game/match_prompt.cpp
  src/game/match_choice.cpp
  src/game/special_screens.cpp
  src/game/attract_scenes.cpp
  src/game/cabinet_input.cpp
  src/game/credit_screen.cpp
  src/game/sound_port.cpp
  src/game/sound_tick.cpp
  src/game/channel_volume.cpp
  src/game/dcs_logo.cpp
  src/game/text_render.cpp
  src/game/object_animation.cpp
  src/game/object_strings.cpp
  src/game/high_score_rows.cpp
  src/game/score_tables.cpp
  src/game/progress_ladder.cpp
  src/game/progress_effects.cpp
  src/game/progress_page.cpp
  src/game/select_misc.cpp
  src/game/fireworks.cpp
  src/game/coffin_rise.cpp
  src/game/attract_screens.cpp
  src/game/attract_bios.cpp
  src/game/impact_emitters.cpp
  src/game/particle_effects.cpp
  src/game/particle_eyes.cpp
  src/game/shadow_trail.cpp
  src/game/pin_prompt.cpp
  src/game/lifebar_depth.cpp
  src/game/life_data.cpp
  src/game/announcer_voice.cpp
  src/game/announcer_queue.cpp
  src/game/match_sounds.cpp
  src/game/decimal.cpp
  src/game/life_warning.cpp
  src/game/mat_sounds.cpp
  src/game/particle_debris.cpp
  src/game/particle_sweat.cpp
  src/game/particle_animation.cpp
  src/game/particles.cpp
  src/game/select_clock.cpp
  src/game/select_messages.cpp
  src/game/select_cursor.cpp
  src/game/screen_wipe.cpp
  src/game/selection_wait.cpp
  src/game/initials_entry.cpp
  src/game/select_navigation.cpp
  src/game/ladder_scroll.cpp
  src/game/progress_screen.cpp
  src/game/score_attract.cpp
  src/game/score_validation.cpp
  src/game/high_scores.cpp
  src/game/palette.cpp
  src/game/palette_slots.cpp
  src/game/palette_allocate.cpp
  src/game/palette_cycles.cpp
  src/game/palette_fade.cpp
  src/game/screen_transition.cpp
  src/game/screen_bars.cpp
  src/game/secret.cpp
  ${WWF_XLAT_DIR}/eq.h
)
add_library(wwf_runtime OBJECT ${WWF_RUNTIME_SOURCES})
# src/game uses the source's equates: #include "xlat/eq.h" (tools/xlat/xgen.py)
target_include_directories(wwf_runtime PUBLIC src src/machine ${CMAKE_BINARY_DIR})
target_link_libraries(wwf_runtime PUBLIC SDL2::SDL2)
# Reference player includes translated code. The migration target runs with only the C++ entries.
# The game's execution layer is compiled twice: the standalone player runs its own native entry
# table; the reference build keeps the machine's dispatcher for the translated code. Each
# executable links one variant.
add_library(wwf_execution_game STATIC src/game/execution.cpp)
target_include_directories(wwf_execution_game PRIVATE src src/machine ${CMAKE_BINARY_DIR})
add_library(wwf_execution_reference STATIC src/game/execution.cpp)
target_include_directories(wwf_execution_reference PRIVATE src src/machine ${CMAKE_BINARY_DIR})
target_compile_definitions(wwf_execution_reference PRIVATE WWF_REFERENCE=1)

add_executable(wwf_engine src/main.cpp)
# The standalone game: the same game modules without the virtual CPU (cpu.cpp, machine.cpp), the
# reference's front-end (core_machine.cpp) or the empty translated-module table. game/player.cpp
# provides the Core front-end and game/frame.cpp the frame cycle over the game's direct entries.
set(WWF_GAME_RUNTIME_SOURCES ${WWF_RUNTIME_SOURCES})
list(REMOVE_ITEM WWF_GAME_RUNTIME_SOURCES
  src/core_machine.cpp src/machine/cpu.cpp src/machine/machine.cpp
  ${PROJECT_SOURCE_DIR}/src/machine/no_translated_modules.cpp)
list(APPEND WWF_GAME_RUNTIME_SOURCES src/game/player.cpp)
set(WWF_STANDALONE_SOURCES
  "${PROJECT_SOURCE_DIR}/src/machine/no_translated_modules.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_arena.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_ropes.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_climb.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_move_dispatch.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_drone_script.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_walk.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_animation_checks.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_life_data.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_match_clock.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_arena_effects.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_palette.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_screen_effects.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_progress_overlay.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_dcs_logo.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_button_wait.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_tune_legacy.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_animation_legacy.cpp"
  "${PROJECT_SOURCE_DIR}/src/machine/player_error_log.cpp"
  "${PROJECT_SOURCE_DIR}/src/game/match_intro.cpp"
  "${PROJECT_SOURCE_DIR}/src/game/award_options.cpp"
  "${PROJECT_SOURCE_DIR}/src/game/message_motion.cpp"
  "${PROJECT_SOURCE_DIR}/src/game/award_bars.cpp"
  "${PROJECT_SOURCE_DIR}/src/game/bonus_message.cpp"
  "${PROJECT_SOURCE_DIR}/src/game/combat_messages.cpp"
  "${PROJECT_SOURCE_DIR}/src/video/transition_pixels.cpp")
set(WWF_GAME_SOURCES ${WWF_STANDALONE_SOURCES})
list(REMOVE_ITEM WWF_GAME_SOURCES "${PROJECT_SOURCE_DIR}/src/machine/no_translated_modules.cpp")
add_library(wwf_game_runtime OBJECT ${WWF_GAME_RUNTIME_SOURCES})
target_include_directories(wwf_game_runtime PUBLIC src src/machine ${CMAKE_BINARY_DIR})
target_link_libraries(wwf_game_runtime PUBLIC SDL2::SDL2)
add_executable(wwf_game EXCLUDE_FROM_ALL src/main.cpp ${WWF_GAME_SOURCES})
target_link_libraries(wwf_game PRIVATE wwf_game_runtime wwf_execution_game)
# The player-facing front menu (from the experiments branch): main menu, settings, controls, gamepads,
# stone transitions, training/pause pages and the private co-op lobby. Both executables carry it so the
# shared main.cpp compiles; without --main-menu (and in headless runs) the arcade loop is unchanged.
set(WWF_MENU_SOURCES
  src/front_menu.cpp src/coop.cpp src/coop_lobby.cpp src/coop_relay.cpp src/coop_log.cpp)
if(WIN32)
  list(APPEND WWF_MENU_SOURCES src/coop_relay_dns.cpp)
endif()
foreach(logo BAM3 DNK3 HRT3 LEX3 RZR3 SHN3 UND3 YOK3)
  configure_file(art/logos/${logo}.BDD "${WWF_GEN_DIR}/logos/${logo}.BDD" COPYONLY)
endforeach()
foreach(wrestler BH RR UN YK SM BM DK LX)
  configure_file(art/portraits/${wrestler}.BDD "${WWF_GEN_DIR}/portraits/${wrestler}.BDD" COPYONLY)
  configure_file(art/portraits/${wrestler}.pal "${WWF_GEN_DIR}/portraits/${wrestler}.pal" COPYONLY)
endforeach()
configure_file(art/matchup-hud.BDD "${WWF_GEN_DIR}/matchup-hud.BDD" COPYONLY)
configure_file(art/select-wall.BDD "${WWF_GEN_DIR}/select-wall.BDD" COPYONLY)
set(menu_art "${WWF_GEN_DIR}/front_menu.rgb15")
add_custom_command(OUTPUT "${menu_art}"
  COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/../tools/menu_art.py" "${WWF_ORIG_DIR}/IMG" "${menu_art}"
  DEPENDS ../tools/menu_art.py ../tools/xlat/ximg.py "${WWF_ORIG_DIR}/IMG/AWWFTIT.IMG" "${WWF_ORIG_DIR}/IMG/TITLESC2.IMG"
          art/matchup-hud.BDD "${WWF_ORIG_DIR}/IMG/VS_BK.IMG"
          "${WWF_ORIG_DIR}/IMG/WGSFNT18.IMG" "${WWF_ORIG_DIR}/IMG/WGSFNT14.IMG"
          "${WWF_ORIG_DIR}/IMG/CHOICEBK.IMG" "${WWF_ORIG_DIR}/IMG/GLOWPALS.IMG" "${WWF_ORIG_DIR}/IMG/ARROW10.IMG"
  VERBATIM)
target_sources(wwf_game PRIVATE ${WWF_MENU_SOURCES} "${menu_art}")
target_compile_definitions(wwf_game PRIVATE WWF_FRONT_MENU)
if(WIN32)
  include(cmake/relay_transport.cmake)
  target_link_libraries(wwf_game PRIVATE ws2_32 iphlpapi winhttp windowsapp CURL::libcurl)
endif()
if(WIN32)
  add_custom_command(TARGET wwf_game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL2::SDL2> $<TARGET_FILE_DIR:wwf_game>
    VERBATIM)
endif()
option(WWF_HEADLESS_TESTS "Use a console entry point and load SDL on demand for headless runs on Windows" OFF)
if(WWF_HEADLESS_TESTS AND MSVC)
  target_compile_definitions(wwf_engine PRIVATE SDL_MAIN_HANDLED)
  target_compile_definitions(wwf_game PRIVATE SDL_MAIN_HANDLED)
  target_link_options(wwf_runtime INTERFACE /DELAYLOAD:SDL2.dll)
  target_link_libraries(wwf_runtime INTERFACE delayimp)
  target_link_options(wwf_game_runtime INTERFACE /DELAYLOAD:SDL2.dll)
  target_link_libraries(wwf_game_runtime INTERFACE delayimp)
elseif(TARGET SDL2::SDL2main)
  target_link_libraries(wwf_engine PRIVATE SDL2::SDL2main)
  target_link_libraries(wwf_game PRIVATE SDL2::SDL2main)
endif()
target_link_libraries(wwf_engine PRIVATE wwf_runtime wwf_xgame wwf_execution_reference)
# The same menu sources into the reference build: main.cpp is shared, so it is compiled once with the menu.
target_sources(wwf_engine PRIVATE ${WWF_MENU_SOURCES} "${menu_art}")
target_compile_definitions(wwf_engine PRIVATE WWF_FRONT_MENU)
if(WIN32)
  target_link_libraries(wwf_engine PRIVATE ws2_32 iphlpapi winhttp windowsapp CURL::libcurl)
endif()
if(MSVC)
  target_compile_options(wwf_runtime PUBLIC /W4 /utf-8)
  target_compile_options(wwf_game_runtime PUBLIC /W4 /utf-8)
  target_link_options(wwf_engine PRIVATE /MAP)
  target_link_options(wwf_game PRIVATE /MAP)
  set_property(TARGET wwf_engine PROPERTY WIN32_EXECUTABLE FALSE)
else()
  target_compile_options(wwf_runtime PUBLIC -Wall -Wextra -Wpedantic)
  target_compile_options(wwf_game_runtime PUBLIC -Wall -Wextra -Wpedantic)
endif()

# Generated game tables/ROM images the core reads at run time.
target_compile_definitions(wwf_runtime PUBLIC
  WWF_DEFAULT_PROG="${WWF_XLAT_DIR}"
  WWF_DEFAULT_GEN="${WWF_GEN_DIR}"
  WWF_DEFAULT_IMG="${WWF_ORIG_DIR}/IMG"
  WWF_DEFAULT_SOUNDS="${CMAKE_CURRENT_SOURCE_DIR}/../build/sounds")
target_compile_definitions(wwf_game_runtime PUBLIC
  WWF_DEFAULT_PROG="${WWF_XLAT_DIR}"
  WWF_DEFAULT_GEN="${WWF_GEN_DIR}"
  WWF_DEFAULT_IMG="${WWF_ORIG_DIR}/IMG"
  WWF_DEFAULT_SOUNDS="${CMAKE_CURRENT_SOURCE_DIR}/../build/sounds")


enable_testing()
set(T ${CMAKE_BINARY_DIR}/test_tmp)
file(MAKE_DIRECTORY ${T})

# Scripted sessions (engine --input syntax). Both reach a match from a fresh CMOS: attract, two coins, start, the
# select screen. "attract_to_match" then holds a direction; "fight" walks P1 into the CPU opponent and keeps
# punching and kicking for ~2000 frames, so damage, health and the life bars are exercised.
set(TO_MATCH --input 1500,10,punch1 --input 1800,5,coin1 --input 1830,5,coin1 --input 1900,5,start1
             --input 2300,5,punch1 --input 2600,5,punch1 --input 2900,5,punch1)
set(SCN_attract_to_match_FRAMES 3600)
set(SCN_attract_to_match_INPUT ${TO_MATCH} --input 3000,300,up1+down1+left1)
# two humans fighting each other (4 coins, both start)
set(SCN_fight_2p_FRAMES 9000)
set(TWO_PLAYER_START --input 1500,10,punch1 --input 1800,5,coin1 --input 1830,5,coin1 --input 1860,5,coin1
    --input 1890,5,coin1 --input 1950,5,start1 --input 1990,5,start2)
set(SCN_fight_2p_INPUT ${TWO_PLAYER_START} --input 2300,5,punch1 --input 2330,5,right2
    --input 2360,5,punch2 --input 2600,5,punch1 --input 2630,5,punch2 --input 2900,5,punch1 --input 2930,5,punch2
    --input 3000,6000,right1 --input 3000,6000,left2 --input 3000,6000,punch1,8 --input 3004,6000,kick2,12
    --input 3500,3000,spunch1,20 --input 3600,3000,skick2,24 --input 5000,3000,block2,40)
# Both players hold Up and Start over their home slots to invoke the random wrestler selection.
set(SCN_random_select_FRAMES 3600)
set(SCN_random_select_INPUT ${TWO_PLAYER_START} --input 2120,550,up1 --input 2125,545,start1
    --input 2120,550,up2 --input 2125,545,start2)
# the same two humans with the game's buddy mode (both request it: powerup bits 7 and 8): computer partners, so
# teammates, drones counted and the buddy row of #damage_mod_table
set(SCN_buddy_FRAMES 9000)
set(SCN_buddy_INPUT --powerups 384 ${SCN_fight_2p_INPUT})
# two humans vote COOPERATIVE: the WrestleMania Challenge (royal rumble, a shared life bar against 8 opponents)
set(SCN_rumble_FRAMES 12000)
set(SCN_rumble_INPUT --input 1500,10,punch1 --input 1800,5,coin1 --input 1830,5,coin1 --input 1860,5,coin1
    --input 1890,5,coin1 --input 1950,5,start1 --input 1990,5,start2 --input 2300,5,punch1 --input 2330,5,right2
    --input 2360,5,punch2 --input 2450,5,down1 --input 2460,5,down2 --input 2520,5,punch1 --input 2530,5,punch2
    --input 2800,9000,right1 --input 2800,9000,punch1,8 --input 2804,9000,kick1,12 --input 2800,9000,left2
    --input 2802,9000,punch2,10 --input 2806,9000,skick2,16 --input 3500,6000,spunch1,20)
# the rumble with the CPU squeezed to 6007 instructions a frame from the match on (slow motion, the same in both runs):
# frame ends then fall inside native routines, which must stop there and let the original go on exactly
set(SCN_handover_FRAMES 30000)
set(SCN_handover_INPUT --squeeze 2800 6007 ${SCN_rumble_INPUT} --input 9000,21000,right1 --input 9000,21000,punch1,8
    --input 9004,21000,kick1,12 --input 9000,21000,left2 --input 9002,21000,punch2,10 --input 9006,21000,skick2,16)
# "monkey" sessions: from the match on, pseudo-random sticks and buttons (a function of seed and frame, the same in
# both runs) wander through many moves, throws, grapples and pins that the hand-made scripts do not reach
set(SCN_monkey_1p_FRAMES 20000)
set(SCN_monkey_1p_INPUT ${TO_MATCH} --monkey 1 3000 1)
set(SCN_monkey_2p_FRAMES 30000)
set(SCN_monkey_2p_INPUT --powerups 3 ${SCN_fight_2p_INPUT} --monkey 5 3000 2)
# the 8-on-1 final (royal rumble against all eight): the WWF title (down on SELECT YOUR TITLE), and the ladder
# (CURRENT_LADDER) set one step before the final between its build (frame 2595) and the first NEXT_IN_LADDER
# (2619) - the same write in both runs. Instant combos and monkey input kill drones: the hopper's next wrestler,
# zombies, the killer's reward, drones hitting each other at half damage.
set(SCN_final8_FRAMES 9000)
set(SCN_final8_INPUT --powerups 3 --input 1500,10,punch1 --input 1800,5,coin1 --input 1830,5,coin1
    --input 1900,5,start1 --input 2300,5,punch1 --input 2550,5,down1 --input 2600,5,punch1 --input 2900,5,punch1
    --poke 2605 CURRENT_LADDER LADDER+0xA0 --monkey 12 3000 1)
# the game's own "instant combos" powerup (with and without blocking): combo damage, spared killing blows
set(FIGHT_LONG ${TO_MATCH} --input 3000,6000,right1 --input 3000,6000,punch1,8 --input 3004,6000,kick1,12
    --input 3500,4000,spunch1,20 --input 3600,4000,skick1,24)
set(SCN_combos_FRAMES 9000)
set(SCN_combos_INPUT --powerups 3 ${FIGHT_LONG})
set(SCN_combos_blocking_FRAMES 9000)
set(SCN_combos_blocking_INPUT --powerups 2 ${FIGHT_LONG})
# the game's own "ring outs" powerup: the long fight leaves the ring; out too long is a ring out (adjust_health)
set(SCN_ringouts_FRAMES 12000)
set(SCN_ringouts_INPUT --powerups 4 ${FIGHT_LONG})
# (that fight never leaves the ring, though.) Two humans with the ring-outs powerup: they do - over the ropes with
# ring-outs on, a wrestler is hurt when it lands (kill_when_hit_ground); out too long, hurt every eighth tick
set(SCN_ringouts_2p_FRAMES 9000)
set(SCN_ringouts_2p_INPUT --powerups 4 ${SCN_fight_2p_INPUT})
# the hyper match powerup (both players): animations at double speed (hyper_speed_on halves frame times), fast walk
set(SCN_hyper_2p_FRAMES 9000)
set(SCN_hyper_2p_INPUT --powerups 64 ${SCN_fight_2p_INPUT})
# a skilled drone (p1winstreakd = 5 before drone_calcskill: skill at its cap) against a player who keeps blocking,
# later blocking down+left / down+right: the drone's anti-block scripts, scripts aborted on a block, hard head holds
set(SCN_skilled_blocker_FRAMES 12000)
set(SCN_skilled_blocker_INPUT ${TO_MATCH} --poke 2950 p1winstreakd 5 --input 3000,9000,block1
    --input 5000,1500,down1+left1 --input 6500,1500,down1+right1)
# the game's "no ring" powerup with monkey input: drones outside the ring (drn_ontb / drn_run out of the ring)
set(SCN_monkey_noring_FRAMES 25000)
set(SCN_monkey_noring_INPUT ${TO_MATCH} --powerups 8 --monkey 43 3000 1)
# the player walks into a top corner and climbs the turnbuckle (mode_normal's climb, the original's animation)
set(SCN_climb_FRAMES 6000)
set(SCN_climb_INPUT ${TO_MATCH} --input 3000,3000,up1+right1)
# the player picks Razor (stick right on the select screen) and stands blocking: mode_block of a wrestler other than
# Doink (whose copy differs) - a block held 160 ticks, pushing off from the block with punch
set(SCN_razor_block_FRAMES 9000)
set(SCN_razor_block_INPUT --input 1500,10,punch1 --input 1800,5,coin1 --input 1830,5,coin1 --input 1900,5,start1
    --input 2200,5,right1 --input 2300,5,punch1 --input 2600,5,punch1 --input 2900,5,punch1 --input 3000,6000,block1
    --input 5500,3000,punch1,30)
# monkey input as other wrestlers (stick on the select screen: down = Undertaker, down+right = Yokozuna): their
# running moves (mode_running's chains, moveprog.cpp), the Undertaker's pin, drones against the Undertaker
set(PICK --input 1500,10,punch1 --input 1800,5,coin1 --input 1830,5,coin1 --input 1900,5,start1)
set(SCN_monkey_taker_FRAMES 20000)
set(SCN_monkey_taker_INPUT ${PICK} --input 2200,5,down1 --input 2300,5,punch1 --input 2600,5,punch1
    --input 2900,5,punch1 --monkey 7 3000 1)
# the player mashes super punch and super kick: held by the head, 18 presses reverse out (bozo_check)
set(SCN_bozo_mash_FRAMES 12000)
set(SCN_bozo_mash_INPUT ${PICK} --input 2300,5,punch1 --input 2600,5,punch1 --input 2900,5,punch1
    --input 3000,9000,spunch1,4 --input 3002,9000,skick1,4)
# the Undertaker mashes super punch and super kick: holding a head, his bozo power move and the head hold's moves
set(SCN_taker_mash_FRAMES 12000)
set(SCN_taker_mash_INPUT ${PICK} --input 2200,5,down1 --input 2300,5,punch1 --input 2600,5,punch1 --input 2900,5,punch1
    --input 3000,9000,right1 --input 3000,9000,spunch1,4 --input 3002,9000,skick1,4)
set(SCN_monkey_31_FRAMES 12000)
set(SCN_monkey_31_INPUT ${TO_MATCH} --monkey 31 3000 1)
set(SCN_monkey_yoko_FRAMES 20000)
set(SCN_monkey_yoko_INPUT ${PICK} --input 2200,5,down1 --input 2260,5,right1 --input 2300,5,punch1
    --input 2600,5,punch1 --input 2900,5,punch1 --monkey 9 3000 1)
# attract mode alone (a button past the self-test screen, no coins): the demo matches cycle through the wrestlers.
# 100000 frames: the whole attract loop 8 times over, so the screens shown every 2nd / 8th loop (time and date,
# copyright, AAMA message) come too (they never did while the DMACTRL read was wrong: the attract hung at the DCS
# logo until the watchdog reset the machine).
set(SCN_attract_long_FRAMES 100000)
set(SCN_attract_long_INPUT --input 1500,10,punch1)  # past the self-test screen (fresh CMOS: "any button to continue")
# "combo monkey" for each of the 8 wrestlers (select square: stick moves from Doink's, top left): monkey input that
# also plays the wrestler's real move inputs (--combos: engine/scenarios/combos.txt from tools/combos.py - secret
# moves, head hold moves, charges), coins and start all along so a lost match goes on (continue). Reaches most of
# each wrestler's move code.
set(COMBOS ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/combos.txt)
set(CONTINUE --input 3000,27000,coin1,400 --input 3100,27000,start1,200)
set(PICK_DOINK)
set(PICK_RAZOR --input 2200,5,right1)
set(PICK_TAKER --input 2200,5,down1)
set(PICK_YOKO --input 2200,5,down1 --input 2240,5,right1)
set(PICK_SHAWN --input 2200,5,down1 --input 2240,5,down1)
set(PICK_BAM --input 2200,5,down1 --input 2240,5,down1 --input 2280,5,right1)
set(PICK_BRET --input 2200,5,down1 --input 2240,5,down1 --input 2280,5,down1)
set(PICK_LEX --input 2200,5,down1 --input 2240,5,down1 --input 2280,5,down1 --input 2320,5,right1)
set(COMBO_SCENARIOS)
foreach(w DOINK RAZOR TAKER YOKO SHAWN BAM BRET LEX)
  string(TOLOWER ${w} lw)
  set(SCN_combo_${lw}_FRAMES 30000)
  set(SCN_combo_${lw}_INPUT ${PICK} ${PICK_${w}} --input 2370,5,punch1 --input 2600,5,punch1 --input 2900,5,punch1
      --monkey 101 3000 1 --combos ${COMBOS} ${w} ${CONTINUE})
  list(APPEND COMBO_SCENARIOS combo_${lw})
endforeach()
# the ending: the final (as final8), the player's life kept full and the opponents' at 1 (life_data: 64 bits a
# wrestler, life and displayed life in the low 32) every 120 frames - the player wins the game: INPARTY, fireworks,
# the wrestler's end story, GAME_BEATEN, then game over and attract
set(SCN_ending_FRAMES 12000)
set(SCN_ending_INPUT ${SCN_final8_INPUT} --poke-every 3100 120 life_data 0x00A400A4)
foreach(n 1 2 3 4 5 6 7)
  math(EXPR off "64 * ${n}")
  list(APPEND SCN_ending_INPUT --poke-every 3100 120 life_data+${off} 0x00010001)
endforeach()
# the Undertaker's finishing move (the coffin, FINISEQ.ASM; the only finish the shipped game enables:
# NUM_TAKER_FINISHES = 1): up, down, punch on a dead opponent at the taker's 2nd pin. The combo monkey as the
# Undertaker, opponents' life kept at 1 and p1pins at 2 (the 32-bit write zeroes p2pins too) - seed 303 does it.
set(SCN_taker_coffin_FRAMES 30000)
set(SCN_taker_coffin_INPUT ${PICK} ${PICK_TAKER} --input 2370,5,punch1 --input 2600,5,punch1 --input 2900,5,punch1
    --monkey 303 3000 1 --combos ${COMBOS} TAKER ${CONTINUE} --poke-every 3100 120 life_data 0x00A400A4
    --poke-every 3100 120 life_data+64 0x00010001 --poke-every 3100 120 life_data+128 0x00010001
    --poke-every 3100 120 life_data+192 0x00010001 --poke-every 3100 60 p1pins 2)
# the operator's settings (--adjust FRAME N VALUE, --custom-message, --dip-on: src/cmos_settings.cpp), written at
# frame 1450 once the game has set its adjustments up at power-on. settings_hard / settings_easy: free play (19) -
# start and continue without coins -, difficulty (14) 10 / 1, game timer speed (25) 5 / 1, big heads (26) 2, winner
# mode (27) 3; the combo monkey as Bret / Lex. settings_attract: the custom message, attract music on (17 = 0),
# time and date in the attract mode (DIP DPTDON, bit 4).
set(FREE_PLAY --input 1500,10,punch1 --adjust 1450 19 1)
set(SCN_settings_hard_FRAMES 25000)
set(SCN_settings_hard_INPUT ${FREE_PLAY} --adjust 1450 14 10 --adjust 1450 25 5 --adjust 1450 26 2
    --input 1900,5,start1 ${PICK_BRET} --input 2370,5,punch1 --input 2600,5,punch1 --input 2900,5,punch1
    --monkey 101 3000 1 --combos ${COMBOS} BRET --input 3100,22000,start1,200)
set(SCN_settings_easy_FRAMES 25000)
set(SCN_settings_easy_INPUT ${FREE_PLAY} --adjust 1450 14 1 --adjust 1450 25 1 --adjust 1450 27 3
    --input 1900,5,start1 ${PICK_LEX} --input 2370,5,punch1 --input 2600,5,punch1 --input 2900,5,punch1
    --monkey 202 3000 1 --combos ${COMBOS} LEX --input 3100,22000,start1,200)
set(SCN_settings_attract_FRAMES 40000)
set(SCN_settings_attract_INPUT --dip-on 4 --input 1500,10,punch1 --adjust 1450 17 0
    --custom-message 1450 "WELCOME TO THE PORT|NATIVE CODE INSIDE|HAVE FUN")
# The port's own start (the default, no --arcade-boot: core.h CoreConfig): no self-test, free play. The
# scenarios above are timed from the board's power-on and run with --arcade-boot (QUICK_SCENARIOS do not).
# quick_start: start without coins straight from the attract, the select, a monkey match, start again for continues
# (free play) and the 2nd player joining mid-game. quick_attract: the attract loop from the quick start.
set(SCN_quick_start_FRAMES 20000)
set(SCN_quick_start_INPUT --input 300,5,start1 --input 700,5,punch1 --input 1000,5,punch1 --input 1300,5,punch1
    --monkey 17 1400 1 --input 1500,18000,start1,300 --input 9000,5,start2 --input 9100,5,punch2
    --input 9400,5,punch2 --input 9700,5,punch2)
set(SCN_quick_attract_FRAMES 30000)
set(SCN_quick_attract_INPUT)
# clock_out: a match whose clock is put at 20 seconds (match_time = tens 2, ones 0) runs out - the last ten seconds
# (red digits, the warning sounds) and the time-out, which no fight reaches on its own.
set(SCN_clock_out_FRAMES 4000)
set(SCN_clock_out_INPUT --input 300,5,start1 --input 700,5,punch1 --input 1000,5,punch1 --input 1300,5,punch1
    --poke 1500 match_time 0x00000002 --monkey 23 1400 1)
set(QUICK_SCENARIOS quick_start quick_attract clock_out)
set(SCN_fight_FRAMES 5200)
set(SCN_fight_INPUT ${TO_MATCH} --input 3000,2200,right1 --input 3000,2200,punch1,10 --input 3005,2200,kick1,14
                    --input 4000,600,spunch1,22 --input 4600,600,skick1,26)


# The CMOS (operator settings, high scores) is the engine's file: a setting made in one session is there in the next.
# Difficulty (adjustment 14) 7 in the first; the second starts from that file; its byte (CMOS byte 0x876) must be 7.
add_test(NAME cmos_clean COMMAND ${CMAKE_COMMAND} -E remove -f ${T}/persist.cmos)
add_test(NAME cmos_first COMMAND wwf_engine --headless 1500 --cmos ${T}/persist.cmos --adjust 1450 14 7)
add_test(NAME cmos_second COMMAND wwf_engine --headless 300 --cmos ${T}/persist.cmos)
add_test(NAME cmos_persists COMMAND ${Python3_EXECUTABLE} -c
         "import sys; d=open(sys.argv[1],'rb').read(); sys.exit(0 if d[0x876]==7 else 1)" ${T}/persist.cmos)
set_tests_properties(cmos_clean PROPERTIES FIXTURES_SETUP cmos_clean)
set_tests_properties(cmos_first PROPERTIES FIXTURES_REQUIRED cmos_clean FIXTURES_SETUP cmos_first)
set_tests_properties(cmos_second PROPERTIES FIXTURES_REQUIRED cmos_first FIXTURES_SETUP cmos_second)
set_tests_properties(cmos_persists PROPERTIES FIXTURES_REQUIRED cmos_second)

# A truncated FWM3 snapshot is rejected before it can touch the machine: the loader reads every fixed field
# into a local and commits only after the whole prefix has arrived. The complete file still loads.
add_test(NAME pause_menu COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/pause_menu.py" $<TARGET_FILE:wwf_game>)
set_tests_properties(pause_menu PROPERTIES TIMEOUT 120)
add_test(NAME training_mode COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/training_mode.py" $<TARGET_FILE:wwf_game>)
set_tests_properties(training_mode PROPERTIES TIMEOUT 600)
add_test(NAME training_route COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/training_route.py" $<TARGET_FILE:wwf_game>)
set_tests_properties(training_route PROPERTIES TIMEOUT 300)
add_test(NAME video_widescreen_transitions COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/widescreen_transitions.py" $<TARGET_FILE:wwf_game>)
set_tests_properties(video_widescreen_transitions PROPERTIES TIMEOUT 180)
add_test(NAME front_menu COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/front_menu.py" $<TARGET_FILE:wwf_game>)
set_tests_properties(front_menu PROPERTIES TIMEOUT 300)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../build/sounds/sounds.txt")
  add_test(NAME front_menu_audio COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/tests/front_menu_audio.py"
           $<TARGET_FILE:wwf_game> "${CMAKE_CURRENT_SOURCE_DIR}/../build/sounds")
  set_tests_properties(front_menu_audio PROPERTIES TIMEOUT 600)
endif()
add_test(NAME state_truncated_snapshot COMMAND ${Python3_EXECUTABLE}
         ${CMAKE_CURRENT_SOURCE_DIR}/../tools/check_state_truncation.py $<TARGET_FILE:wwf_game> ${T}/truncation)

# The crash fix the engine's frame keeps: a buddy drone given wrestler number 7 - which does not
# exist; the game would jump to address 0 - is made number 6 (Doink) before the next frame runs.
add_test(NAME frame_crash_fix COMMAND wwf_engine --headless 4 --cmos ${T}/crashfix.cmos --poke 1 0x010E9DD0 7
         --watch 0x010E9DD0)
set_tests_properties(frame_crash_fix PROPERTIES PASS_REGULAR_EXPRESSION "frame 2 = 0x00000006")

# Gate 2 (natives): per session, the engine with the native replacements and without them; equal states, and every
# replacement must actually have run (not only declined to the original).
set(NATIVE_SCENARIOS attract_to_match fight fight_2p random_select buddy rumble handover combos combos_blocking monkey_1p monkey_2p
    final8 ringouts ringouts_2p hyper_2p skilled_blocker monkey_noring climb razor_block monkey_taker monkey_yoko bozo_mash taker_mash monkey_31
    attract_long ending taker_coffin settings_hard settings_easy settings_attract ${COMBO_SCENARIOS})
foreach(scn ${NATIVE_SCENARIOS})
  set(SCN_${scn}_INPUT --arcade-boot ${SCN_${scn}_INPUT})
endforeach()
list(APPEND NATIVE_SCENARIOS ${QUICK_SCENARIOS})

set(REPORTS)
set(BLIT_REPORTS)
foreach(scn ${NATIVE_SCENARIOS})
  math(EXPR last "${SCN_${scn}_FRAMES} - 1")
  add_test(NAME natives_${scn}_clean COMMAND ${CMAKE_COMMAND} -E remove -f
           ${T}/${scn}_orig.cmos ${T}/${scn}_native.cmos ${T}/${scn}_orig.bin ${T}/${scn}_native.bin)
  add_test(NAME natives_${scn}_original
    COMMAND wwf_engine --headless ${SCN_${scn}_FRAMES} --cmos ${T}/${scn}_orig.cmos --no-natives --no-training ${SCN_${scn}_INPUT}
            --save-state ${last} ${T}/${scn}_orig.bin --trace ${T}/${scn}_orig.trace --trace-game
            --video-crosscheck --blit-report ${T}/${scn}.blits)
  list(APPEND BLIT_REPORTS ${T}/${scn}.blits)
  add_test(NAME natives_${scn}_native
    COMMAND wwf_engine --headless ${SCN_${scn}_FRAMES} --cmos ${T}/${scn}_native.cmos --no-training ${SCN_${scn}_INPUT}
            --save-state ${last} ${T}/${scn}_native.bin --trace ${T}/${scn}_native.trace --trace-game
            --report ${T}/${scn}.report
            --video-crosscheck --blit-report ${T}/${scn}_native.blits)
  list(APPEND BLIT_REPORTS ${T}/${scn}_native.blits)
  list(APPEND REPORTS ${T}/${scn}.report)
  # The game's state (--trace-game: RAM without the processes' stacks and saved registers, the DMA queue; the picture,
  # palette, sound and CMOS), every frame: native code may do the original's work its own way (docs/AUDIT.md 4), but
  # the game must come out the same. The machine's own state (registers, stacks) is not compared any more.
  add_test(NAME natives_${scn}_equal COMMAND ${CMAKE_COMMAND} -E compare_files ${T}/${scn}_orig.trace ${T}/${scn}_native.trace)
  # the first frame that differs
  add_test(NAME natives_${scn}_every_frame
           COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/trace_diff.py
                   ${T}/${scn}_orig.trace ${T}/${scn}_native.trace)
  set_tests_properties(natives_${scn}_clean PROPERTIES FIXTURES_SETUP n_${scn}_clean)
  set_tests_properties(natives_${scn}_original natives_${scn}_native PROPERTIES
                       FIXTURES_REQUIRED n_${scn}_clean FIXTURES_SETUP n_${scn}_runs)
  set_tests_properties(natives_${scn}_equal natives_${scn}_every_frame PROPERTIES FIXTURES_REQUIRED n_${scn}_runs)
endforeach()
# The scenario runs: up to 100000 frames, with the video and audio crosschecks - the long ones take 250 s and more,
# past ctest's usual 300 s on a loaded machine
foreach(scn ${NATIVE_SCENARIOS})
  set_tests_properties(natives_${scn}_original natives_${scn}_native PROPERTIES TIMEOUT 900)
endforeach()

add_test(NAME random_select_reaches_target_search COMMAND ${CMAKE_COMMAND} -E cat ${T}/random_select.report)
set_tests_properties(random_select_reaches_target_search PROPERTIES FIXTURES_REQUIRED n_random_select_runs
    PASS_REGULAR_EXPRESSION "branch select: random cursor seeks its target +[1-9][0-9]*")

# Every natives.txt entry has native code registered at its address (an unregistered entry still splits the
# original's blocks there: tools/natives_check.py).
add_test(NAME natives_registered COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/natives_check.py
         ${CMAKE_CURRENT_BINARY_DIR}/natives.txt ${WWF_XLAT_DIR}/symbols.txt
         ${T}/fight.report)
set_tests_properties(natives_registered PROPERTIES FIXTURES_REQUIRED n_fight_runs)

# The engine's blitter against the core's on random blits: also the kinds the game never draws (blit_absent.txt).

# The engine's blitter (src/video) against the core's: every session's original run draws each blit with both and
# stops at the first pixel they write differently (--video-crosscheck). Here: every rule of the blitter was exercised.
add_test(NAME video_blit_features COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/blit_features.py
         --absent ${CMAKE_CURRENT_SOURCE_DIR}/native/blit_absent.txt ${BLIT_REPORTS})
# Which branches of the native code the sessions reach (informational: run ctest -R natives_coverage -V).
add_test(NAME natives_coverage COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/../tools/coverage_union.py
         --unreachable ${CMAKE_CURRENT_SOURCE_DIR}/native/unreachable.txt ${REPORTS})
set(_runs)
foreach(scn ${NATIVE_SCENARIOS})
  list(APPEND _runs n_${scn}_runs)
endforeach()
set_tests_properties(natives_coverage video_blit_features PROPERTIES FIXTURES_REQUIRED "${_runs}")

add_subdirectory(tests/benches EXCLUDE_FROM_ALL)
