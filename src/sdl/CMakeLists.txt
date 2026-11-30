add_executable(m2emu
  main.cpp
)

target_link_libraries(m2emu
  PRIVATE
    m2core
    m2_project_options
    SDL3::SDL3
)
