include(FetchContent)
FetchContent_Declare(frontend_json
  URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.11.3
  URL_HASH SHA256=0d8ef5af7f9794e3263480193c491549b2ba6cc74bb018906202ada498a79406
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR m2-fetch-only)
FetchContent_MakeAvailable(frontend_json)
add_library(m2frontend STATIC input_config.cpp config.cpp library.cpp zip_rom.cpp software_db.cpp readiness.cpp)
target_include_directories(m2frontend PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(m2frontend SYSTEM PRIVATE ${frontend_json_SOURCE_DIR}/single_include)
target_link_libraries(m2frontend PUBLIC m2core PRIVATE m2_project_options)

find_package(ZLIB REQUIRED)
target_link_libraries(m2frontend PUBLIC ZLIB::ZLIB)
target_compile_definitions(m2frontend PRIVATE M2_SOFTWARE_DB_PATH="${PROJECT_SOURCE_DIR}/data/software_db.json")
configure_file(${PROJECT_SOURCE_DIR}/data/software_db.json ${PROJECT_BINARY_DIR}/data/software_db.json COPYONLY)
install(FILES ${PROJECT_SOURCE_DIR}/data/software_db.json DESTINATION share/m2emulator/data)
