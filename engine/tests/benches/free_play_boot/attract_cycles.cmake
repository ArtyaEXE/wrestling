cmake_minimum_required(VERSION 3.16)
file(MAKE_DIRECTORY attract_cycles)

function(compare_attract name frames)
  set(dir "${CMAKE_CURRENT_BINARY_DIR}/attract_cycles")
  file(REMOVE "${dir}/${name}-ref.cmos" "${dir}/${name}-game.cmos")
  execute_process(COMMAND "${PLAYER}" --no-natives --headless "${frames}" --trace-game
                          --trace "${name}.trace" --cmos "${name}-ref.cmos" ${ARGN}
                  WORKING_DIRECTORY "${dir}" RESULT_VARIABLE result OUTPUT_QUIET ERROR_VARIABLE error)
  if(NOT result STREQUAL "0")
    message(FATAL_ERROR "${name} reference failed (${result}): ${error}")
  endif()
  execute_process(COMMAND "${PROBE}" --headless "${frames}" --trace-game
                          --compare-trace "${name}.trace" --cmos "${name}-game.cmos" ${ARGN}
                  WORKING_DIRECTORY "${dir}" RESULT_VARIABLE result OUTPUT_VARIABLE report ERROR_VARIABLE error)
  if(NOT result STREQUAL "0")
    message(FATAL_ERROR "${name} player failed (${result}): ${error}")
  endif()
  foreach(counter "frame dispatches" "synchronous dispatches" "synchronous calls" "traps")
    if(NOT report MATCHES "CPU ${counter} 0[\r\n]")
      message(FATAL_ERROR "${name}: virtual CPU entered while running attract mode (${counter})")
    endif()
  endforeach()
  if(name STREQUAL "operator" AND NOT report MATCHES "branch scrn_scaleout: scaled out +[1-9]")
    message(FATAL_ERROR "The operator page did not finish scaling out")
  endif()
  if(name STREQUAL "standard" AND NOT report MATCHES "branch aama_message +[1-9]")
    message(FATAL_ERROR "The attract cycle did not reach the advisory")
  endif()
  message(STATUS "${name}: all ${frames} frames matched without CPU dispatch")
endfunction()

compare_attract(standard 110000)
compare_attract(operator 16000 --custom-message 1 "NEW SEASON|HAVE FUN|WELCOME")

execute_process(COMMAND "${PROBE}" --headless 24000 --dip-on 4 --cmos ""
                WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/attract_cycles"
                RESULT_VARIABLE result OUTPUT_VARIABLE report ERROR_VARIABLE error)
if(NOT result STREQUAL "0" OR NOT report MATCHES "branch attract_mode: the long pass +[1-9]")
  message(FATAL_ERROR "Attract mode with the cabinet clock DIP enabled failed (${result}): ${error}")
endif()
foreach(counter "frame dispatches" "synchronous dispatches" "synchronous calls" "traps")
  if(NOT report MATCHES "CPU ${counter} 0[\r\n]")
    message(FATAL_ERROR "The cabinet clock DIP entered the virtual CPU (${counter})")
  endif()
endforeach()
message(STATUS "cabinet clock DIP: the standalone attract loop completed without CPU dispatch")
