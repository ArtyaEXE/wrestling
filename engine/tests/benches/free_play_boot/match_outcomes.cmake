cmake_minimum_required(VERSION 3.16)
file(MAKE_DIRECTORY match_outcomes)

if(CHAMPIONSHIP)
  set(outcomes championship)
else()
  set(outcomes win continue expire)
endif()
foreach(outcome IN LISTS outcomes)
  if(outcome STREQUAL "championship")
    include("${CMAKE_CURRENT_LIST_DIR}/championship.cmake")
  elseif(outcome STREQUAL "win")
    set(frames 3450)
    # Doink, Intercontinental. Two falls against Bam Bam, then a new fight against Undertaker.
    set(input 300,5,start1 400,5,punch1 500,4,punch1 850,4,punch1
              1000,2450,punch1,8 1002,2450,spunch1,8 1000,2450,right1)
    set(events "index1 frame 401 = 0xFFFF0006" "SPRCSTR+0x1910 frame 558 = 0x00010005"
               "p1rounds frame 1786 = 0x00000001" "p1rounds frame 3157 = 0x00000002"
               "match_winner frame 3157 = 0x00000001" "CURRENT_LADDER frame 3349 = 0x011B4420"
               "SPRCSTR+0x1910 frame 3387 = 0x00010002" "GAMSTATE frame 3447 = 0x00000004")
  else()
    # Undertaker, WWF. Both outcomes share the same input through the Continue offer.
    set(input 300,5,start1 360,3,down1 400,5,punch1 474,4,down1 500,4,punch1
              850,4,punch1 1000,35,right1 1036,3,punch1)
    set(events "p1rounds frame 3723 = 0x00010000" "p1rounds frame 6241 = 0x00020000"
               "match_winner frame 6241 = 0x00000002" "PSTATUS frame 6682 = 0x00010000"
               "GAMSTATE frame 6684 = 0x00000002")
    if(outcome STREQUAL "continue")
      set(frames 7082)
      list(APPEND input 6700,5,start1 6780,4,punch1 6920,4,punch1)
      list(APPEND events "PSTATUS frame 6702 = 0x00000001" "GAMSTATE frame 6941 = 0x00000004"
                         "GAMSTATE frame 7080 = 0x00000004")
    else()
      set(frames 7873)
      list(APPEND events "PSTATUS frame 7639 = 0x00000000" "GAMSTATE frame 7640 = 0x00000007"
                         "GAMSTATE frame 7871 = 0x00000001")
    endif()
  endif()
  set(buttons)
  foreach(press IN LISTS input)
    list(APPEND buttons --input "${press}")
  endforeach()
  foreach(side reference native)
    if(side STREQUAL "reference")
      set(command "${PLAYER}" --no-natives --trace "${outcome}.trace")
    else()
      set(command "${PROBE}" --compare-trace "${outcome}.trace")
    endif()
    file(REMOVE "match_outcomes/${outcome}-${side}.cmos")
    execute_process(COMMAND ${command} --headless ${frames} --trace-game ${buttons} --cmos "${outcome}-${side}.cmos"
                    --watch GAMSTATE --watch PSTATUS --watch p1rounds --watch match_winner
                    --watch index1 --watch CURRENT_LADDER --watch SPRCSTR+0x1910 ${extra_watches}
                    WORKING_DIRECTORY match_outcomes RESULT_VARIABLE status OUTPUT_VARIABLE log ERROR_VARIABLE err)
    if(NOT status STREQUAL "0")
      message(FATAL_ERROR "${outcome} ${side}: ${err}")
    endif()
    if(side STREQUAL "native")
      foreach(branch "direct C++ process wake" "task slept directly" "task ended directly" "wake via CPU dispatch")
        string(REPLACE "+" "[+]" pattern "${branch}")
        if(NOT log MATCHES "branch scheduler: ${pattern} +([0-9]+)")
          message(FATAL_ERROR "${outcome}: missing scheduler counter for ${branch}")
        endif()
        if(branch STREQUAL "wake via CPU dispatch" AND CMAKE_MATCH_1 GREATER 0)
          message(FATAL_ERROR "${outcome}: a routine process wake returned to the CPU dispatcher")
        elseif(NOT branch STREQUAL "wake via CPU dispatch" AND CMAKE_MATCH_1 EQUAL 0)
          message(FATAL_ERROR "${outcome}: no ${branch}")
        endif()
        message(STATUS "${outcome}: ${branch} = ${CMAKE_MATCH_1}")
      endforeach()
    endif()
    foreach(event IN LISTS events)
      string(FIND "${log}" "watch ${event}" pos)
      if(pos EQUAL -1)
        message(FATAL_ERROR "${outcome} ${side}: missing ${event}")
      endif()
    endforeach()
  endforeach()
  message(STATUS "${outcome}: result and all ${frames} frames matched without translated modules")
endforeach()
