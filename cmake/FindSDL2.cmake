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
  FetchContent_MakeAvailable(SDL)
endif()
