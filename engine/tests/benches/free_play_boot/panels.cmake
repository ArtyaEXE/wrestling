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
  execute_process(COMMAND "${PROBE}" --headless ${frames} --trace-game --compare-trace "${name}.trace"
                  --cmos "" --watch royal_rumble ${ARGN}
                  WORKING_DIRECTORY panel_routes RESULT_VARIABLE status OUTPUT_VARIABLE log ERROR_VARIABLE err)
  if(NOT status STREQUAL "0")
    message(FATAL_ERROR "${name} standalone route failed: ${err}")
  endif()
  foreach(counter "frame dispatches" "synchronous dispatches" "synchronous calls" "traps")
    if(NOT log MATCHES "CPU ${counter} 0[\r\n]")
      message(FATAL_ERROR "${name}: panel route used CPU ${counter}")
    endif()
  endforeach()
  if(name STREQUAL "rumble" AND NOT log MATCHES "watch royal_rumble frame 502 = 0x00000001")
    message(FATAL_ERROR "The two cursors did not select Royal Rumble")
  endif()
  if(name STREQUAL "rumble" AND NOT log MATCHES "branch do_game_over +1[\r\n]")
    message(FATAL_ERROR "The Royal Rumble offer did not expire into Game Over")
  endif()
  if(name STREQUAL "rumble-accept" AND NOT log MATCHES "branch match flow: returned from Royal Rumble Continue +1[\r\n]")
    message(FATAL_ERROR "The player did not return from Royal Rumble Continue")
  endif()
endfunction()

set(branch "panel transition: restored from snapshot")
set(pregame "pregame: restored return from snapshot")
set(selection "match selection: restored return from snapshot")
set(solo --input 300,5,start1 --input 400,5,punch1 --input 500,4,punch1 --input 850,4,punch1)
record_panel_route(solo 906 320 ${solo})
set(start "--start-state;320;solo-start.state")
foreach(frame 330 410)
  check_task_snapshot(panel_routes solo.trace first-selection ${frame} 445 "${selection}" 1 "${start}" ${solo})
endforeach()
# Restore each part of the belt question and continue into the fight.
foreach(frame 439 465 506 529)
  check_task_snapshot(panel_routes solo.trace pregame-solo ${frame} 866 "${pregame}" 1 "${start}" ${solo})
endforeach()
# Close the belt prompt, open the ladder page, close its doors and open them into the match.
check_task_snapshot(panel_routes solo.trace solo 541 560 "${branch}" 1 "${start}" ${solo})
check_task_snapshot(panel_routes solo.trace solo 566 595 "${branch}" 1 "${start}" ${solo})
check_task_snapshot(panel_routes solo.trace solo 845 866 "${branch}" 1 "${start}" ${solo})
check_task_snapshot(panel_routes solo.trace solo 870 905 "${branch}" 1 "${start}" ${solo})

set(versus --input 300,5,start1 --input 301,4,start2 --input 400,5,punch1 --input 404,5,punch2
           --input 500,4,punch1 --input 501,4,punch2)
record_panel_route(versus 656 430 ${versus})
set(start "--start-state;430;versus-start.state")
# The two-player choice goes straight to the doors.
check_task_snapshot(panel_routes versus.trace pregame-versus 494 655 "${pregame}" 1 "${start}" ${versus})
check_task_snapshot(panel_routes versus.trace versus 610 655 "${branch}" 1 "${start}" ${versus})

set(rumble ${versus} --input 480,5,down1 --input 480,5,down2)
record_panel_route(rumble 4785 430 ${rumble})
set(start "--start-state;430;rumble-start.state")
foreach(frame 494 511)
  check_task_snapshot(panel_routes rumble.trace pregame-rumble ${frame} 655 "${pregame}" 1 "${start}" ${rumble})
endforeach()
foreach(frame 3350 3650)
  check_task_snapshot(panel_routes rumble.trace rumble-result ${frame} 3825
                      "match ending: restored return from snapshot" 1 "${start}" ${rumble})
endforeach()
set(rumble_accept ${rumble} --input 3860,5,start1 --input 3861,5,start2 --input 3910,5,punch1 --input 3911,5,punch2)
record_panel_route(rumble-accept 4350 3830 ${rumble_accept})
set(start "--start-state;3830;rumble-accept-start.state")
# Use the shared pre-input anchor for both outcomes after the loss.
check_task_snapshot(panel_routes rumble.trace rumble-expire 4760 4785 "do_game_over" 1 "${start}" ${rumble})
check_task_snapshot(panel_routes rumble-accept.trace rumble-accept 3850 3980 "${selection}" 1 "${start}" ${rumble_accept})
# Keep the second player's streak in the upper word while selecting the human-win outcome.
set(start "--start-state;3650;rumble-result-reference-3650.state")
set(rumble_win --poke 3650 p1winstreak 0x00010001)
compare_task_route(panel_routes rumble-win 6458 "champion screen: tag team initials" ${start} ${rumble_win})
check_task_snapshot(panel_routes rumble-win.trace rumble-award 4410 6235
                    "match ending: restored return from snapshot" 1 "${start}" ${rumble_win})

record_panel_route(attract 6980 3985)
set(start "--start-state;3985;attract-start.state")
# Close the doors before the demo, then close and reopen the horizontal lines around the hints.
check_task_snapshot(panel_routes attract.trace attract 4080 4150 "${branch}" 1 "${start}")
check_task_snapshot(panel_routes attract.trace attract 6907 6936 "${branch}" 1 "${start}")
check_task_snapshot(panel_routes attract.trace attract 6949 6979 "${branch}" 1 "${start}")

set(secret --input 80,12,up1+punch1+block1+spunch1+up2+punch2+block2+spunch2 --input 92,66,down1+down2)
record_panel_route(secret 160 135 ${secret})
foreach(frame 144 146)
  check_task_snapshot(panel_routes secret.trace hidden-backdrop ${frame} 154 "nested screen: restored return from snapshot"
                      1 "--start-state;135;secret-start.state" ${secret})
endforeach()

message(STATUS "Panel transitions, pregame, first selection and both Rumble Continue outcomes matched in all four FWM3 save/load combinations")
