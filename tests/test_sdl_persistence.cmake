file(REMOVE_RECURSE "${TEST_DIR}")
file(MAKE_DIRECTORY "${TEST_DIR}")
set(nvram "${TEST_DIR}/battmem")
set(card "${TEST_DIR}/card")
# Two relative branches loop in the mirrored ROM without guest assets.
string(ASCII 72 1 1 4 75 254 254 252 boot_loop)
file(WRITE "${TEST_DIR}/idle.rom" "${boot_loop}")

function(run_emulator expected_result expected_error)
  execute_process(
    COMMAND "${EMU}" --rom "${TEST_DIR}/idle.rom" --uncapped --max-frames 2 ${ARGN}
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error
    TIMEOUT 20
  )
  if(NOT result STREQUAL expected_result OR NOT error MATCHES "${expected_error}")
    message(FATAL_ERROR "m2emu exited with ${result}\n${output}\n${error}")
  endif()
endfunction()

run_emulator(0 "" --nvram "${nvram}")
file(READ "${nvram}" initial HEX)
if(NOT initial STREQUAL "000000000000000000000000000000")
  message(FATAL_ERROR "Unexpected initial BattMem image: ${initial}")
endif()

set(saved "M2 BattMem test")
file(WRITE "${nvram}" "${saved}")
run_emulator(0 "" --nvram "${nvram}")
file(READ "${nvram}" restored)
if(NOT restored STREQUAL saved)
  message(FATAL_ERROR "m2emu changed an existing BattMem image: ${restored}")
endif()

file(APPEND "${nvram}" "!")
run_emulator(1 "Invalid 15-byte BattMem image" --nvram "${nvram}")
file(READ "${nvram}" invalid)
if(NOT invalid STREQUAL "${saved}!")
  message(FATAL_ERROR "m2emu overwrote the malformed BattMem image")
endif()

run_emulator(1 "--storage-card requires --storage-card-rom" --storage-card "${card}")
run_emulator(1 "Invalid Microslot configuration ROM" --storage-card-rom "${nvram}")
