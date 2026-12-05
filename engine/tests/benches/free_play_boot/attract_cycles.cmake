cmake_minimum_required(VERSION 3.16)
include("${CMAKE_CURRENT_LIST_DIR}/task_snapshots.cmake")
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
  if(NOT report MATCHES "branch attract screen: typed return +[1-9]" OR
     report MATCHES "branch attract screen: restored return from snapshot +[1-9]")
    message(FATAL_ERROR "${name}: cold play did not use typed attract returns exclusively")
  endif()
  if(name STREQUAL "operator" AND NOT report MATCHES "branch scrn_scaleout: scaled out +[1-9]")
    message(FATAL_ERROR "The operator page did not finish scaling out")
  endif()
  if(name STREQUAL "standard" AND NOT report MATCHES "branch aama_message +[1-9]")
    message(FATAL_ERROR "The attract cycle did not reach the advisory")
  endif()
  message(STATUS "${name}: all ${frames} frames matched without CPU dispatch")
endfunction()

set(operator_message --custom-message 1 "NEW SEASON|HAVE FUN|WELCOME")
set(secret_inputs --input 80,12,up1+punch1+block1+spunch1+up2+punch2+block2+spunch2 --input 92,66,down1+down2)
compare_attract(standard 110000)
compare_attract(operator 16000 ${operator_message})
compare_attract(secret 200 ${secret_inputs})

set(imported "attract screen: restored return from snapshot")
check_task_snapshot(attract_cycles standard.trace score-reveal 82 115 "${imported}" 1 "")
check_task_snapshot(attract_cycles standard.trace logo 3180 4050 "${imported}" 1 "")
check_task_snapshot(attract_cycles standard.trace credits 4965 5305 "${imported}" 2 "")
check_task_snapshot(attract_cycles operator.trace operator-scale 10030 10270 "${imported}" 2 "" ${operator_message})
check_task_snapshot(attract_cycles secret.trace secret-key 155 195 "${imported}" 1 "" ${secret_inputs})

# The first credits page sleeps in process slot two. Obtain its saved stack
# pointer from the original snapshot, then substitute a known but unrelated exit.
execute_process(COMMAND "${PROBE}" --start-state 4965 credits-reference-4965.state --headless 4966
                        --watch PRCSTR+0xc40 --cmos ""
                WORKING_DIRECTORY attract_cycles RESULT_VARIABLE result OUTPUT_VARIABLE log ERROR_VARIABLE error)
if(NOT result STREQUAL "0" OR NOT log MATCHES "watch PRCSTR[+]0xc40 frame 4965 = (0x[0-9A-F]+)")
  message(FATAL_ERROR "Could not identify the saved credits return (${result}): ${error}")
endif()
set(credits_stack "${CMAKE_MATCH_1}")
execute_process(COMMAND "${PROBE}" --start-state 4965 credits-reference-4965.state --headless 5305 --cmos ""
                        --poke 4965 "${credits_stack}" ATTRACT::aama_message.after_do_the_grad_thang
                WORKING_DIRECTORY attract_cycles RESULT_VARIABLE result OUTPUT_QUIET ERROR_VARIABLE error)
if(result STREQUAL "0" OR NOT error MATCHES "invalid presentation task continuation")
  message(FATAL_ERROR "Credits accepted a return from a different screen (${result}): ${error}")
endif()
message(STATUS "Five attract returns matched in all four snapshot combinations; the wrong screen return was rejected")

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
