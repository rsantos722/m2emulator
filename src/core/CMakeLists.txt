add_library(m2core STATIC
  src/common/log.cpp
  src/common/scheduler.cpp
  src/bus/address_bus.cpp
  src/cpu/ppc602.cpp
  src/cpu/ppc602_integer.cpp
  src/cpu/ppc602_memory.cpp
  src/cpu/ppc602_system.cpp
  src/cpu/ppc602_float.cpp
  src/bda/control_port.cpp
  src/bda/mpeg.cpp
  src/bda/mpeg_video.cpp
  src/bda/bda.cpp
  src/bda/triangle_engine.cpp
  src/bda/triangle_rasterizer.cpp
  src/bda/dspp.cpp
  src/bda/vdu.cpp
  src/cde/bridgit.cpp
  src/cde/cde.cpp
  src/cde/batt_clock.cpp
  src/cde/storage_card.cpp
  src/boards/board.cpp
  src/media/disc_image.cpp
  src/cde/lccd.cpp
  src/media/boot_rom.cpp
  src/machine/machine.cpp
)

target_include_directories(m2core
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(m2core
  PUBLIC
    m2_project_options
)
