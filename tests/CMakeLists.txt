function(m2_add_unit_test test_name source_file)
  add_executable(${test_name} ${source_file})
  target_link_libraries(${test_name}
    PRIVATE
      m2core
      m2_project_options
  )
  add_test(NAME ${test_name} COMMAND ${test_name})
endfunction()

m2_add_unit_test(test_common test_common.cpp)
m2_add_unit_test(test_bus_and_profiles test_bus_and_profiles.cpp)
m2_add_unit_test(test_cpu_and_machine test_cpu_and_machine.cpp)
m2_add_unit_test(test_machine_profiler test_machine_profiler.cpp)
m2_add_unit_test(test_ppc602 test_ppc602.cpp)
m2_add_unit_test(test_ppc602_doze test_ppc602_doze.cpp)
m2_add_unit_test(test_ppc602_dispatch test_ppc602_dispatch.cpp)

m2_add_unit_test(test_disc_and_interrupts test_disc_and_interrupts.cpp)

m2_add_unit_test(test_vdu test_vdu.cpp)

m2_add_unit_test(test_bridgit_host test_bridgit_host.cpp)

m2_add_unit_test(test_triangle_engine test_triangle_engine.cpp)

m2_add_unit_test(test_dspp test_dspp.cpp)

m2_add_unit_test(test_control_port test_control_port.cpp)

m2_add_unit_test(test_disc_streaming test_disc_streaming.cpp)
m2_add_unit_test(test_panasonic_optical test_panasonic_optical.cpp)
m2_add_unit_test(test_panasonic_superdisk test_panasonic_superdisk.cpp)

m2_add_unit_test(test_mpeg test_mpeg.cpp)

m2_add_unit_test(test_triangle_pixels test_triangle_pixels.cpp)
m2_add_unit_test(test_triangle_flat_fill test_triangle_flat_fill.cpp)

m2_add_unit_test(test_mpeg_intra test_mpeg_intra.cpp)

m2_add_unit_test(test_mpeg_prediction test_mpeg_prediction.cpp)

m2_add_unit_test(test_batt_storage test_batt_storage.cpp)
m2_add_unit_test(test_persistent_memory test_persistent_memory.cpp)

if(TARGET m2emulator AND NOT CMAKE_CROSSCOMPILING)
  add_test(NAME test_gui_persistence
    COMMAND ${CMAKE_COMMAND}
      -DEMU=$<TARGET_FILE:m2emulator>
      -DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/gui-persistence
      -P ${CMAKE_CURRENT_SOURCE_DIR}/test_gui_persistence.cmake
  )
  set_tests_properties(test_gui_persistence PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;SDL_AUDIODRIVER=dummy"
  )
endif()

m2_add_unit_test(test_bin_cue test_bin_cue.cpp)
m2_add_unit_test(test_konami_arcade test_konami_arcade.cpp)
m2_add_unit_test(test_ymz280b test_ymz280b.cpp)

m2_add_unit_test(test_chd test_chd.cpp)
target_include_directories(test_chd SYSTEM PRIVATE "${libchdr_SOURCE_DIR}/deps/miniz-3.1.1")

m2_add_unit_test(test_media_peripherals test_media_peripherals.cpp)
m2_add_unit_test(test_cdrdao_toc test_cdrdao_toc.cpp)

function(m2_add_frontend_test name source)
  add_executable(${name} ${source})
  target_link_libraries(${name} PRIVATE m2frontend m2_project_options)
  add_test(NAME ${name} COMMAND ${name})
endfunction()
m2_add_frontend_test(test_frontend_config test_frontend_config.cpp)

m2_add_frontend_test(test_frontend_library test_frontend_library.cpp)

m2_add_frontend_test(test_frontend_db_and_zip test_frontend_db_and_zip.cpp)
target_compile_definitions(test_frontend_db_and_zip PRIVATE M2_TEST_SOFTWARE_DB="${PROJECT_SOURCE_DIR}/data/software_db.json")

m2_add_frontend_test(test_frontend_input_console test_frontend_input_console.cpp)
