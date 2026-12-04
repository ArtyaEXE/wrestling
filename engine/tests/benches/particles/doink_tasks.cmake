cmake_minimum_required(VERSION 3.16)

file(MAKE_DIRECTORY doink_tasks)
file(REMOVE doink_tasks/seed.cmos doink_tasks/reference.cmos doink_tasks/player.cmos)

function(run_game stage executable)
  execute_process(COMMAND "${executable}" --no-sound --cmos "${stage}.cmos" ${ARGN}
                  WORKING_DIRECTORY doink_tasks RESULT_VARIABLE result OUTPUT_QUIET ERROR_VARIABLE diagnostic)
  if(NOT result STREQUAL "0")
    message(FATAL_ERROR "${stage} failed (${result}): ${diagnostic}")
  endif()
endfunction()

# Reach the same match and RNG state as the cabinet's bozo_mash test before resuming both builds.
list(REMOVE_ITEM INPUT --arcade-boot)
run_game(seed "${REFERENCE}" --no-natives --arcade-boot --headless 3001 --save-state 3000 match.state ${INPUT})
set(replay --start-state 3000 match.state --headless 12000 --trace-game ${INPUT})
run_game(reference "${REFERENCE}" --no-natives ${replay} --trace reference.trace)
run_game(player "${PLAYER}" ${replay} --compare-trace reference.trace --report player.report)

file(READ doink_tasks/player.report report)
foreach(counter "frame dispatches" "synchronous dispatches" "synchronous calls" "traps")
  if(NOT report MATCHES "CPU ${counter} 0\n")
    message(FATAL_ERROR "The player's CPU ${counter} counter is nonzero or missing")
  endif()
endforeach()
foreach(probe "FRQDELDIE" "FRANIMQ: the end of the list" "one_spark: last frame" "DELOBJDIE"
              "hold reversal: checked without the caller stack word" "bozo_check: reversal")
  if(NOT report MATCHES "branch ${probe} +[1-9][0-9]*\n")
    message(FATAL_ERROR "The replay did not exercise ${probe}")
  endif()
endforeach()
message(STATUS "Doink smoke, sparks and direct hold reversal matched on 9000 frames with zero CPU entries")
