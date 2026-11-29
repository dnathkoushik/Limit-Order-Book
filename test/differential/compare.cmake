# Runs the fork's and upstream's replay_digest on the same stream and fails at
# the first digest line where they differ (see replay_digest.cpp).
#
#   cmake -DFORK=exe -DUPSTREAM=exe -DINITIAL=file -DORDERS=file -DOUT_DIR=dir -P compare.cmake

foreach(var FORK UPSTREAM INITIAL ORDERS OUT_DIR)
  if(NOT DEFINED ${var})
    message(FATAL_ERROR "compare.cmake: -D${var}=... is required")
  endif()
endforeach()

foreach(side FORK UPSTREAM)
  string(TOLOWER ${side} name)
  set(out ${OUT_DIR}/${name}.digest)
  execute_process(
    COMMAND ${${side}} --initial ${INITIAL} --orders ${ORDERS} --out ${out}
    RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "${name} replay exited with ${rc}")
  endif()
  file(STRINGS ${out} ${name}_lines)
endforeach()

list(LENGTH fork_lines n_fork)
list(LENGTH upstream_lines n_upstream)
if(n_fork EQUAL 0)
  message(FATAL_ERROR "the fork's replay wrote no digests")
endif()

set(n ${n_fork})
if(n_upstream LESS n)
  set(n ${n_upstream})
endif()
math(EXPR last "${n} - 1")
foreach(i RANGE ${last})
  list(GET fork_lines ${i} a)
  list(GET upstream_lines ${i} b)
  if(NOT a STREQUAL b)
    message(FATAL_ERROR "fork and upstream diverge at digest line ${i}:\n  fork:     ${a}\n  upstream: ${b}")
  endif()
endforeach()
if(NOT n_fork EQUAL n_upstream)
  message(FATAL_ERROR "digest counts differ: fork ${n_fork}, upstream ${n_upstream}")
endif()

list(GET fork_lines -1 final)
message(STATUS "fork and upstream agree on all ${n_fork} digests (${final})")
