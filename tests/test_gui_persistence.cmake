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
    message(FATAL_ERROR "m2emulator exited with ${result}\n${output}\n${error}")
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
  message(FATAL_ERROR "m2emulator changed an existing BattMem image: ${restored}")
endif()

file(APPEND "${nvram}" "!")
run_emulator(1 "Invalid 15-byte BattMem image" --nvram "${nvram}")
file(READ "${nvram}" invalid)
if(NOT invalid STREQUAL "${saved}!")
  message(FATAL_ERROR "m2emulator overwrote the malformed BattMem image")
endif()

run_emulator(1 "--storage-card requires --storage-card-rom" --storage-card "${card}")
run_emulator(1 "Invalid Microslot configuration ROM" --storage-card-rom "${nvram}")

set(eeprom "${TEST_DIR}/93c46")
set(timekeeper "${TEST_DIR}/m48t58")
run_emulator(0 "" --profile konami --eeprom "${eeprom}" --timekeeper "${timekeeper}")
file(SIZE "${eeprom}" eeprom_size)
file(SIZE "${timekeeper}" timekeeper_size)
if(NOT eeprom_size EQUAL 128 OR NOT timekeeper_size EQUAL 8192)
  message(FATAL_ERROR "m2emulator created invalid Konami backing sizes")
endif()

file(READ "${eeprom}" eeprom_before HEX)
file(READ "${timekeeper}" timekeeper_before HEX)
run_emulator(0 "" --profile konami --arcade-hires --arcade-dips 0xfe
  --eeprom "${eeprom}" --timekeeper "${timekeeper}")
file(READ "${eeprom}" eeprom_after HEX)
file(READ "${timekeeper}" timekeeper_after HEX)
if(NOT eeprom_after STREQUAL eeprom_before OR NOT timekeeper_after STREQUAL timekeeper_before)
  message(FATAL_ERROR "m2emulator changed Konami backing during an idle boot")
endif()

file(APPEND "${eeprom}" "!")
run_emulator(1 "Invalid 128-byte arcade memory image" --profile konami --eeprom "${eeprom}")
file(SIZE "${eeprom}" rejected_size)
if(NOT rejected_size EQUAL 129)
  message(FATAL_ERROR "m2emulator overwrote a malformed serial EEPROM image")
endif()

# Shared profiles are expanded before explicit flags, regardless of argument order.
# Full profiles include irrelevant hardware defaults such as arcade_dips=255.
set(profile "${TEST_DIR}/fz35s.m2profile.json")
file(WRITE "${profile}" "{\"preset\":\"FZ35S\",\"boot_rom\":\"deliberately-missing.rom\",\"arcade_dips\":255,\"pad_count\":8,\"control_port_mode\":\"Flightstick\",\"arcade_lightgun_crosshair\":true}")
run_emulator(0 "" --config "${profile}" --lightgun --crosshair --sram "${TEST_DIR}/sram")
file(SIZE "${TEST_DIR}/sram" sram_size)
if(NOT sram_size EQUAL 131072)
  message(FATAL_ERROR "m2emulator created an invalid SRAM backing")
endif()
