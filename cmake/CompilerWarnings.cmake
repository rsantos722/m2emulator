function(m2_apply_project_options target_name)
  target_compile_features(${target_name} INTERFACE cxx_std_20)

  if(MSVC)
    target_compile_options(${target_name} INTERFACE
      /W4
      /permissive-
      /Zc:__cplusplus
      /utf-8
      # Disable FP contraction and fast-math so PPC602 & Triangle Engine
      # floating-point behavior stays consistent across compilers/platforms.
      /fp:precise
      /fp:contract-
    )
    target_compile_definitions(${target_name} INTERFACE
      NOMINMAX
      WIN32_LEAN_AND_MEAN
    )
  else()
    target_compile_options(${target_name} INTERFACE
      -Wall
      -Wextra
      -Wpedantic
      -Wconversion
      -Wsign-conversion
      -Wno-unused-parameter
      # Deterministic IEEE-754 floating-point across GCC, Apple Clang, and Android NDK.
      -ffp-contract=off
      -fno-fast-math
      # Math functions need not set errno, so floor/sqrt and friends can be
      # inlined. Every floating-point result stays the same.
      -fno-math-errno
    )
  endif()
endfunction()
