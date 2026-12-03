if (NOT TARGET SDL2::SDL2)
  include(FetchContent)
  if (DEFINED XSYSTEM4_SDL_SOURCE_DIR AND EXISTS "${XSYSTEM4_SDL_SOURCE_DIR}/CMakeLists.txt")
    FetchContent_Declare(
      SDL
      SOURCE_DIR "${XSYSTEM4_SDL_SOURCE_DIR}"
    )
  else()
    FetchContent_Declare(
      SDL
      GIT_REPOSITORY https://github.com/kichikuou/SDL.git
      GIT_TAG 81ff5e50a46b807458a1b8148b2a1a3c6db25163
    )
  endif()
  set(SDL_PTHREADS ON CACHE BOOL "Use POSIX threads for multi-threading" FORCE)
  set(SDL_SHARED OFF CACHE BOOL "Build shared SDL2" FORCE)
  set(SDL_STATIC ON CACHE BOOL "Build static SDL2" FORCE)
  set(SDL_TEST OFF CACHE BOOL "Build SDL2 tests" FORCE)
  set(SDL_ASSERTIONS "disabled" CACHE STRING "Disable SDL assertion prompts" FORCE)
  FetchContent_MakeAvailable(SDL)

  if (EMSCRIPTEN AND TARGET SDL2-static)
    # Strip SDL_assert.c's browser window.prompt fallback without mutating the SDL source tree.
    set(_sdl_assert_orig "${sdl_SOURCE_DIR}/src/SDL_assert.c")
    set(_sdl_assert_gen "${sdl_BINARY_DIR}/retrom_SDL_assert.c")
    file(READ "${_sdl_assert_orig}" _sdl_assert_text)
    string(REGEX REPLACE
      "#if defined\\(__EMSCRIPTEN__\\)\n[ \t]*/\\* This is nasty, but we can't block on a custom UI\\. \\*/.*#elif defined\\(HAVE_STDIO_H\\)"
      "#if defined(__EMSCRIPTEN__)\n        state = SDL_ASSERTION_IGNORE;\n#elif defined(HAVE_STDIO_H)"
      _sdl_assert_patched "${_sdl_assert_text}")
    if (_sdl_assert_patched MATCHES "window\\.prompt")
      message(FATAL_ERROR "Failed to strip window.prompt from SDL_assert.c")
    endif()
    file(WRITE "${_sdl_assert_gen}" "${_sdl_assert_patched}")
    get_target_property(_sdl_sources SDL2-static SOURCES)
    list(TRANSFORM _sdl_sources REPLACE "^.*/src/SDL_assert\\.c$" "${_sdl_assert_gen}")
    list(TRANSFORM _sdl_sources REPLACE "^src/SDL_assert\\.c$" "${_sdl_assert_gen}")
    set_target_properties(SDL2-static PROPERTIES SOURCES "${_sdl_sources}")
    target_include_directories(SDL2-static PRIVATE "${sdl_SOURCE_DIR}/src")
  endif()
endif()
