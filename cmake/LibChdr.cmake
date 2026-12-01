include(FetchContent)

# Fetch sources first so the separate add_subdirectory can exclude upstream tools
# from the default build. All codec dependencies are linked statically.
FetchContent_Declare(libchdr
  URL https://codeload.github.com/rtissera/libchdr/tar.gz/bdbb008d64e3356dc7cb1ec8a9fb8e14fa8334ba
  URL_HASH SHA256=fad3679e0df3c8c8da4f62a088281344174e4cd4d234fdc465b81a957776b59e
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR m2-fetch-only
)
FetchContent_MakeAvailable(libchdr)

function(m2_add_libchdr)
  set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
  set(BUILD_SHARED_LIBS OFF)
  set(WITH_SYSTEM_ZLIB OFF)
  set(WITH_SYSTEM_ZSTD OFF)
  set(CHDR_WANT_RAW_DATA_SECTOR ON)
  set(CHDR_WANT_SUBCODE ON)
  set(CHDR_VERIFY_BLOCK_CRC ON)
  set(MINIZ_DEFLATE_APIS "${M2_BUILD_TESTS}")
  add_subdirectory("${libchdr_SOURCE_DIR}" "${libchdr_BINARY_DIR}" EXCLUDE_FROM_ALL)
  target_include_directories(chdr-static SYSTEM INTERFACE "${libchdr_SOURCE_DIR}/include")
endfunction()
m2_add_libchdr()
