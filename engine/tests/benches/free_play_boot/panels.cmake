cmake_minimum_required(VERSION 3.16)
include("${CMAKE_CURRENT_LIST_DIR}/task_snapshots.cmake")
file(MAKE_DIRECTORY panel_routes)

function(record_panel_route name frames anchor)
  execute_process(COMMAND "${PLAYER}" --no-natives --headless ${frames} --trace-game --trace "${name}.trace"
                  --cmos "" --snapshot ${anchor} "${name}-start.state" ${ARGN}
                  WORKING_DIRECTORY panel_routes RESULT_VARIABLE status OUTPUT_QUIET ERROR_VARIABLE err)
  if(NOT status STREQUAL "0")
    message(FATAL_ERROR "${name} reference route failed: ${err}")
  endif()
  execute_process(COMMAND "${PROBE}" --headless ${frames} --trace-game --compare-trace "${name}.trace" --cmos "" ${ARGN}
                  WORKING_DIRECTORY panel_routes RESULT_VARIABLE status OUTPUT_VARIABLE log ERROR_VARIABLE err)
  if(NOT status STREQUAL "0")
    message(FATAL_ERROR "${name} standalone route failed: ${err}")
  endif()
  foreach(counter "frame dispatches" "synchronous dispatches" "synchronous calls" "traps")
    if(NOT log MATCHES "CPU ${counter} 0[\r\n]")
      message(FATAL_ERROR "${name}: panel route used CPU ${counter}")
    endif()
  endforeach()
endfunction()

set(branch "panel transition: restored from snapshot")
set(solo --input 300,5,start1 --input 400,5,punch1 --input 500,4,punch1 --input 850,4,punch1)
record_panel_route(solo 906 530 ${solo})
set(start "--start-state;530;solo-start.state")
# Close the belt prompt, open the ladder page, close its doors and open them into the match.
check_task_snapshot(panel_routes solo.trace solo 541 560 "${branch}" 1 "${start}" ${solo})
check_task_snapshot(panel_routes solo.trace solo 566 595 "${branch}" 1 "${start}" ${solo})
check_task_snapshot(panel_routes solo.trace solo 845 866 "${branch}" 1 "${start}" ${solo})
check_task_snapshot(panel_routes solo.trace solo 870 905 "${branch}" 1 "${start}" ${solo})

set(versus --input 300,5,start1 --input 301,4,start2 --input 400,5,punch1 --input 404,5,punch2
           --input 500,4,punch1 --input 501,4,punch2)
record_panel_route(versus 656 530 ${versus})
# The two-player choice goes straight to the doors.
check_task_snapshot(panel_routes versus.trace versus 610 655 "${branch}" 1 "--start-state;530;versus-start.state" ${versus})

record_panel_route(attract 6980 3985)
set(start "--start-state;3985;attract-start.state")
# Close the doors before the demo, then close and reopen the horizontal lines around the hints.
check_task_snapshot(panel_routes attract.trace attract 4080 4150 "${branch}" 1 "${start}")
check_task_snapshot(panel_routes attract.trace attract 6907 6936 "${branch}" 1 "${start}")
check_task_snapshot(panel_routes attract.trace attract 6949 6979 "${branch}" 1 "${start}")

message(STATUS "Eight active panel routes matched in all four FWM3 save/load combinations")
