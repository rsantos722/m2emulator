add_executable(m2emu-cli
  main.cpp
)

target_link_libraries(m2emu-cli
  PRIVATE
    m2core
    m2_project_options
)
