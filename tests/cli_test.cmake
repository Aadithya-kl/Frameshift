# Exercise the public argument parser and JSON encoder in a CPU-only build.
function(run_cli expected)
  execute_process(COMMAND "${CLI}" ${ARGN} RESULT_VARIABLE status
                  OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 10)
  if(NOT "${status}" STREQUAL "${expected}")
    message(FATAL_ERROR "${ARGN} returned ${status}, expected ${expected}. ${err}")
  endif()
  set(output "${out}" PARENT_SCOPE)
endfunction()

run_cli(2 simulate --seconds 1e200)
run_cli(2 simulate --unit-ms 1e-9)
run_cli(2 config validate --pid 1 --process example.exe)
run_cli(2 config validate --interval-ms)
run_cli(0 simulate --policy unrestricted --seconds 0.006 --unit-ms 20)
string(JSON simulated GET "${output}" simulated)
string(JSON frames GET "${output}" frames)
string(JSON share GET "${output}" inference_share)
string(JSON stall GET "${output}" longest_stall_ms)
# The first frame takes 5 ms. The first unit cannot finish in the remaining 1 ms.
if(NOT simulated OR NOT frames EQUAL 1 OR NOT stall EQUAL 6 OR share LESS 0.1666 OR share GREATER 0.1668)
  message(FATAL_ERROR "Unexpected short-run metrics ${output}")
endif()
