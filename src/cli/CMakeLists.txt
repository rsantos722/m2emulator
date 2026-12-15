add_executable(m2emulator-cli
  main.cpp
)

find_package(Threads REQUIRED)

target_link_libraries(m2emulator-cli
  PRIVATE
    m2frontend
    m2_project_options
    Threads::Threads
)
