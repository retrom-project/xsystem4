cmake_minimum_required(VERSION 3.14)

if (CMAKE_VERSION VERSION_GREATER_EQUAL "3.24.0")
  cmake_policy(SET CMP0135 NEW)
endif()

project(xsystem4-retrom-deps)

include(ExternalProject)

set(XSYSTEM4_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/../../.." CACHE PATH "xsystem4 root")
get_filename_component(XSYSTEM4_SOURCE_DIR "${XSYSTEM4_SOURCE_DIR}" ABSOLUTE)
set(XSYSTEM4_DOWNLOAD_DIR "${CMAKE_CURRENT_BINARY_DIR}/downloads" CACHE PATH "dependency download cache")
set(XSYSTEM4_STAGE_DIR "${CMAKE_CURRENT_BINARY_DIR}/stage" CACHE PATH "staged static deps prefix")
set(XSYSTEM4_SDL_SOURCE_DIR "" CACHE PATH "optional pre-fetched kichikuou/SDL directory")
set(XSYSTEM4_CGLM_SOURCE_DIR "" CACHE PATH "optional pre-fetched cglm directory")
set(XSYSTEM4_INSTALL_DIR "${CMAKE_CURRENT_BINARY_DIR}/install" CACHE PATH "xsystem4 wasm output dir")

set(COMMON_FLAGS "-sWASM_WORKERS=1 -pthread --use-port=ogg --use-port=vorbis --use-port=libpng -ffile-prefix-map=${XSYSTEM4_SOURCE_DIR}=. -ffile-prefix-map=${CMAKE_CURRENT_BINARY_DIR}=/build")

set(COMMON_CMAKE_ARGS
  -DCMAKE_BUILD_TYPE=${CMAKE_BUILD_TYPE}
  -DCMAKE_TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}
  -DCMAKE_FIND_ROOT_PATH=${XSYSTEM4_STAGE_DIR}
  -DCMAKE_STAGING_PREFIX:PATH=${XSYSTEM4_STAGE_DIR}
  -DCMAKE_INSTALL_PREFIX:PATH=${XSYSTEM4_STAGE_DIR}
  -DCMAKE_C_FLAGS=${COMMON_FLAGS}
  -DCMAKE_CXX_FLAGS=${COMMON_FLAGS}
)

ExternalProject_Add(
  libffi
  DOWNLOAD_DIR ${XSYSTEM4_DOWNLOAD_DIR}
  URL https://github.com/libffi/libffi/releases/download/v3.4.7/libffi-3.4.7.tar.gz
  URL_HASH SHA1=b07136211f47fa30c0512ebd7484fde724978d99
  CONFIGURE_COMMAND emconfigure <SOURCE_DIR>/configure
                      --host=wasm32-unknown-emscripten
                      --prefix=${XSYSTEM4_STAGE_DIR}
                      --disable-shared
                      CFLAGS=${COMMON_FLAGS}
  BUILD_COMMAND emmake make -j4
  INSTALL_COMMAND emmake make install
)

ExternalProject_Add(
  libjpeg-turbo
  DOWNLOAD_DIR ${XSYSTEM4_DOWNLOAD_DIR}
  URL https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.1.0/libjpeg-turbo-3.1.0.tar.gz
  URL_HASH SHA1=ba3c0152f14a504018de19c9f62250d8f3351525
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
             -DENABLE_SHARED=OFF
             -DENABLE_STATIC=ON
             -DWITH_SIMD=OFF
)

ExternalProject_Add(
  libwebp
  DOWNLOAD_DIR ${XSYSTEM4_DOWNLOAD_DIR}
  URL https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.3.2.tar.gz
  URL_HASH SHA1=f941661a869df7347d7ca9208acb4e6d41f614de
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
             -DWEBP_LINK_STATIC=OFF
             -DWEBP_BUILD_ANIM_UTILS=OFF
             -DWEBP_BUILD_CWEBP=OFF
             -DWEBP_BUILD_DWEBP=OFF
             -DWEBP_BUILD_GIF2WEBP=OFF
             -DWEBP_BUILD_IMG2WEBP=OFF
             -DWEBP_BUILD_VWEBP=OFF
             -DWEBP_BUILD_WEBPINFO=OFF
             -DWEBP_BUILD_WEBPMUX=OFF
             -DWEBP_BUILD_EXTRAS=OFF
             -DWEBP_BUILD_WEBP_JS=OFF
             -DWEBP_USE_THREAD=OFF
)

ExternalProject_Add(
  libsndfile
  DOWNLOAD_DIR ${XSYSTEM4_DOWNLOAD_DIR}
  GIT_REPOSITORY https://github.com/kichikuou/libsndfile.git
  GIT_TAG be82f4be73c77f1e759bda9dfe1625204441465a
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
             -DCMAKE_MODULE_PATH=${XSYSTEM4_SOURCE_DIR}/cmake
             -DBUILD_SHARED_LIBS=OFF
             -DBUILD_PROGRAMS=OFF
             -DBUILD_EXAMPLES=OFF
             -DBUILD_TESTING=OFF
             -DENABLE_CPACK=OFF
)

ExternalProject_Add(
  libdeflate
  DOWNLOAD_DIR ${XSYSTEM4_DOWNLOAD_DIR}
  URL https://github.com/ebiggers/libdeflate/releases/download/v1.25/libdeflate-1.25.tar.gz
  URL_HASH SHA1=7e70557d094b54c3ee16f6c012976dc8d685b22a
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
             -DCMAKE_POLICY_VERSION_MINIMUM=3.5
             -DLIBDEFLATE_BUILD_SHARED_LIB=OFF
             -DLIBDEFLATE_GZIP_SUPPORT=OFF
             -DLIBDEFLATE_BUILD_GZIP=OFF
)

ExternalProject_Add(
  xsystem4
  SOURCE_DIR ${XSYSTEM4_SOURCE_DIR}
  CMAKE_ARGS ${COMMON_CMAKE_ARGS}
             -DCMAKE_MODULE_PATH=${XSYSTEM4_SOURCE_DIR}/cmake
             -DXSYSTEM4_SDL_SOURCE_DIR=${XSYSTEM4_SDL_SOURCE_DIR}
             -DXSYSTEM4_CGLM_SOURCE_DIR=${XSYSTEM4_CGLM_SOURCE_DIR}
             -DXSYSTEM4_INSTALL_DIR=${XSYSTEM4_INSTALL_DIR}
  BUILD_ALWAYS YES
)

ExternalProject_Add_StepDependencies(xsystem4 configure
  libffi libjpeg-turbo libwebp libsndfile libdeflate)
