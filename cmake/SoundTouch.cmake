include(FetchContent)
# SoundTouch (LGPL-2.1) time-stretches host audio output when emulation runs
# below full speed. Built from source here so its upstream -ffast-math never
# reaches this project; it only touches the frontend's audio, never emulation.
FetchContent_Declare(soundtouch_src
  URL https://codeberg.org/soundtouch/soundtouch/archive/2.4.0.tar.gz
  URL_HASH SHA256=b54ca9724afcf0b8c5326a0afb1b1676f2b892ee01c57d5312232ce4bc27a077
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SOURCE_SUBDIR m2-fetch-only)
FetchContent_MakeAvailable(soundtouch_src)
set(_st "${soundtouch_src_SOURCE_DIR}/source/SoundTouch")
add_library(soundtouch STATIC
  ${_st}/AAFilter.cpp
  ${_st}/cpu_detect_x86.cpp
  ${_st}/FIFOSampleBuffer.cpp
  ${_st}/FIRFilter.cpp
  ${_st}/InterpolateCubic.cpp
  ${_st}/InterpolateLinear.cpp
  ${_st}/InterpolateShannon.cpp
  ${_st}/mmx_optimized.cpp
  ${_st}/RateTransposer.cpp
  ${_st}/SoundTouch.cpp
  ${_st}/sse_optimized.cpp
  ${_st}/TDStretch.cpp)
target_include_directories(soundtouch SYSTEM PUBLIC "${soundtouch_src_SOURCE_DIR}/include")
target_compile_definitions(soundtouch PUBLIC SOUNDTOUCH_FLOAT_SAMPLES)
if(MSVC)
  target_compile_options(soundtouch PRIVATE /fp:precise /fp:contract- /w)
else()
  target_compile_options(soundtouch PRIVATE -ffp-contract=off -fno-fast-math -w)
endif()
unset(_st)
