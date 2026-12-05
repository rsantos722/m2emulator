include(FetchContent)
FetchContent_Declare(imgui_src
  URL https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.91.9b
  URL_HASH SHA256=8e1bbc76c71d74fef2fb85db7e7ca8eba13d6a86623c54992b60162db554ffdb
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR m2-fetch-only)
FetchContent_MakeAvailable(imgui_src)
add_library(imgui STATIC
  ${imgui_src_SOURCE_DIR}/imgui.cpp
  ${imgui_src_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_src_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_src_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_src_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(imgui SYSTEM PUBLIC ${imgui_src_SOURCE_DIR} ${imgui_src_SOURCE_DIR}/backends)
target_link_libraries(imgui PRIVATE ${CMAKE_DL_LIBS})
if(MSVC)
  target_compile_options(imgui PRIVATE /fp:precise /fp:contract-)
else()
  target_compile_options(imgui PRIVATE -ffp-contract=off -fno-fast-math)
endif()
