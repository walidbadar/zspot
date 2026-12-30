# Copyright (c) 2026 Muhammad Waleed Badar
# SPDX-License-Identifier: GPL-3.0-only
#
# zspot: Spotify Connect receiver library for Zephyr RTOS.

if(CONFIG_ZSPOT)

zephyr_library_named(zspot)

# Public C API
zephyr_include_directories(${ZEPHYR_CURRENT_MODULE_DIR}/include)

# Private headers (protocol core + Zephyr port) and the Tremor decoder
zephyr_library_include_directories(
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/third_party/tremor
)

# Spotify protocol implementation (derived from cspot)
zephyr_library_sources(
  src/core/AccessKeyFetcher.cpp
  src/core/ApResolve.cpp
  src/core/AuthChallenges.cpp
  src/core/CDNAudioFile.cpp
  src/core/LoginBlob.cpp
  src/core/MercurySession.cpp
  src/core/PlainConnection.cpp
  src/core/PlaybackState.cpp
  src/core/Session.cpp
  src/core/Shannon.cpp
  src/core/ShannonConnection.cpp
  src/core/SpircHandler.cpp
  src/core/TimeProvider.cpp
  src/core/TrackPlayer.cpp
  src/core/TrackQueue.cpp
  src/core/TrackReference.cpp
  src/core/Utils.cpp
)

# Zephyr port layer
zephyr_library_sources(
  src/port/crypto.cpp
  src/port/http.cpp
  src/port/json.cpp
  src/port/json_glue.c
  src/port/log.cpp
  src/port/mem.c
  src/port/mod_exp.cpp
  src/port/protobuf.cpp
  src/port/thread.cpp
)
zephyr_library_sources_ifdef(CONFIG_ZSPOT_EXTERNAL_HEAP src/port/new.cpp)
zephyr_library_sources_ifdef(CONFIG_ZSPOT_MDNS src/port/mdns.c)
zephyr_library_sources_ifdef(CONFIG_ZSPOT_ZEROCONF src/port/zeroconf.cpp)
zephyr_library_sources_ifdef(CONFIG_ZSPOT_I2S_SINK src/audio/i2s_sink.c)

# C API facade
zephyr_library_sources(src/api/zspot_api.cpp)

# Zephyr builds native targets with -fno-reorder-functions. With that option
# GCC 16 gives the cold half of a function exception tables that the unwinder
# cannot match, and an exception thrown there aborts instead of being caught.
if(CONFIG_ARCH_POSIX)
  include(CheckCXXCompilerFlag)
  check_cxx_compiler_flag(-fno-reorder-blocks-and-partition ZSPOT_HAS_NO_PARTITION)
  if(ZSPOT_HAS_NO_PARTITION)
    zephyr_library_compile_options(-fno-reorder-blocks-and-partition)
  endif()
endif()

# Tremor (integer Ogg Vorbis decoder, BSD licence)
file(GLOB ZSPOT_TREMOR_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/tremor/*.c)
zephyr_library_sources(${ZSPOT_TREMOR_SOURCES})
set_source_files_properties(${ZSPOT_TREMOR_SOURCES} PROPERTIES
  COMPILE_OPTIONS "-Wno-unused-variable;-Wno-unused-but-set-variable;-Wno-unused-label;-Wno-sign-compare;-Wno-char-subscripts;-Wno-misleading-indentation;-Wno-maybe-uninitialized;-Dalloca=__builtin_alloca;$<$<BOOL:${CONFIG_ZSPOT_EXTERNAL_HEAP}>:-DZSPOT_TREMOR_ALLOC>"
)

# Protocol buffers, generated at build time with Zephyr's nanopb module. Its
# compiler is the grpcio-tools package of the Python that python3 runs, or a
# protoc on the PATH: without either the build would stop later, at nanopb,
# with less to go by.
find_program(ZSPOT_PROTOC protoc)
execute_process(
  COMMAND python3 -c "import grpc_tools.protoc"
  RESULT_VARIABLE ZSPOT_GRPC_TOOLS_MISSING
  OUTPUT_QUIET ERROR_QUIET
)
if(NOT ZSPOT_PROTOC AND ZSPOT_GRPC_TOOLS_MISSING)
  cmake_path(SET ZSPOT_REQUIREMENTS NORMALIZE
    ${ZEPHYR_CURRENT_MODULE_DIR}/scripts/requirements.txt)
  message(FATAL_ERROR
    "zspot needs the protocol buffers compiler. Install it with\n"
    "  pip install -r ${ZSPOT_REQUIREMENTS}\n"
    "or have protoc on the PATH. See \"Requirements\" in doc/getting_started.rst.")
endif()
list(APPEND CMAKE_MODULE_PATH ${ZEPHYR_BASE}/modules/nanopb)
include(nanopb)
file(GLOB ZSPOT_PROTO_FILES ${CMAKE_CURRENT_SOURCE_DIR}/protobuf/*.proto)
zephyr_nanopb_sources(zspot ${ZSPOT_PROTO_FILES})

# Spotify's metadata messages exceed nanopb's 16-bit field limits. This has to
# apply to the nanopb runtime as well, hence the global definition.
zephyr_compile_definitions(PB_FIELD_32BIT)

# PSA Crypto headers
if(TARGET mbedtls_iface)
  zephyr_library_link_libraries(mbedtls_iface)
elseif(TARGET mbedtls)
  zephyr_library_link_libraries(mbedtls)
endif()

endif() # CONFIG_ZSPOT
