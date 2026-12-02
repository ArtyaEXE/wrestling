cmake_minimum_required(VERSION 3.16)

# Each pair starts with identical settings. Keep all files under the bench build directory.
file(MAKE_DIRECTORY no_modules)
file(REMOVE no_modules/board-control.cmos)
execute_process(COMMAND "${PROBE}" --no-natives --arcade-boot --headless 1 --cmos board-control.cmos
                WORKING_DIRECTORY no_modules RESULT_VARIABLE status OUTPUT_QUIET ERROR_VARIABLE diagnostic)
if(NOT status STREQUAL "1" OR NOT diagnostic MATCHES "core fault at frame 0: jump to an address outside the game's code \\(pc [0-9A-F]+ init_prog\\+0x0\\)")
  message(FATAL_ERROR "Translated board startup should be unavailable to the probe (${status}): ${diagnostic}")
endif()

foreach(settings fresh saved corrupt)
  file(REMOVE "no_modules/${settings}.trace")
  foreach(run reference native frontier)
    set(path "no_modules/${settings}-${run}.cmos")
    if(settings STREQUAL "fresh")
      file(REMOVE "${path}")
    elseif(settings STREQUAL "saved")
      configure_file(no_modules/fresh-reference.cmos "${path}" COPYONLY)
    else()
      file(SIZE no_modules/fresh-reference.cmos size)
      string(REPEAT "?" ${size} bytes)
      file(WRITE "${path}" "${bytes}")
    endif()
  endforeach()
  execute_process(COMMAND "${PLAYER}" --no-natives --headless 1 --trace-game --trace ${settings}.trace
                          --cmos ${settings}-reference.cmos WORKING_DIRECTORY no_modules RESULT_VARIABLE status OUTPUT_QUIET)
  if(NOT status STREQUAL "0")
    message(FATAL_ERROR "${settings} CMOS: reference frame failed (${status})")
  endif()
  execute_process(COMMAND "${PROBE}" --headless 1 --trace-game --compare-trace ${settings}.trace
                          --cmos ${settings}-native.cmos WORKING_DIRECTORY no_modules RESULT_VARIABLE status OUTPUT_QUIET)
  if(NOT status STREQUAL "0")
    message(FATAL_ERROR "${settings} CMOS: first frame with an empty module registry failed (${status})")
  endif()

  # A regression to the translated scheduler wake-up would still pass the one-frame test.
  execute_process(COMMAND "${PROBE}" --headless 2 --cmos ${settings}-frontier.cmos WORKING_DIRECTORY no_modules
                  RESULT_VARIABLE status OUTPUT_QUIET ERROR_VARIABLE diagnostic)
  if(status STREQUAL "0")
    message(STATUS "${settings} CMOS: two frames completed without translated modules")
  elseif(status STREQUAL "1" AND diagnostic MATCHES "core fault at frame 1: jump to an address outside the game's code \\(pc [0-9A-F]+ audit_ud\\+0x0\\)")
    message(STATUS "${settings} CMOS: frame 0 matches the reference, frame 1 reached audit_ud without translated modules")
  else()
    message(FATAL_ERROR "${settings} CMOS: unexpected empty-registry result (${status}): ${diagnostic}")
  endif()
endforeach()

# Isolate the first game process after the cabinet uptime task. The normal runs above keep their own timer.
file(REMOVE no_modules/attract.cmos)
execute_process(COMMAND "${PROBE}" --headless 2 --poke 1 playtimer 2 --cmos attract.cmos
                WORKING_DIRECTORY no_modules RESULT_VARIABLE status OUTPUT_QUIET ERROR_VARIABLE diagnostic)
if(status STREQUAL "0")
  message(STATUS "Diagnostic attract startup completed two frames")
elseif(status STREQUAL "1" AND diagnostic MATCHES "core fault at frame 1: jump to an address outside the game's code \\(pc [0-9A-F]+ display_blank\\+0x0\\)")
  message(STATUS "Diagnostic attract startup reached display_blank on frame 1")
else()
  message(FATAL_ERROR "Unexpected diagnostic attract startup result (${status}): ${diagnostic}")
endif()
