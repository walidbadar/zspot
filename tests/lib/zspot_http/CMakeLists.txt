# Copyright (c) 2026 Muhammad Waleed Badar
# SPDX-License-Identifier: GPL-3.0-only

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(zspot_http_test)

set(ZSPOT_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../..)

# The HTTP client of the port and the log module it reports through
target_sources(app PRIVATE src/main.cpp
  ${ZSPOT_ROOT}/lib/zspot/src/port/http.cpp
  ${ZSPOT_ROOT}/lib/zspot/src/port/log.cpp)
target_include_directories(app PRIVATE ${ZSPOT_ROOT}/lib/zspot/src)
# The client names the TLS cipher suites of Mbed TLS, whose headers come with
# its interface library
target_link_libraries(app PRIVATE mbedtls_iface)

# The options of the library, which is not built here: a small limit for the
# test, no server verification (the server is on the loopback interface)
target_compile_definitions(app PRIVATE
  CONFIG_ZSPOT_LOG_LEVEL=0
  CONFIG_ZSPOT_HTTP_TIMEOUT_MS=5000
  CONFIG_ZSPOT_HTTP_RECV_BUF_SIZE=512
  CONFIG_ZSPOT_HTTP_BODY_MAX_SIZE=1024
  CONFIG_ZSPOT_TLS_SEC_TAG=-1
  CONFIG_ZSPOT_TLS_SEC_TAG_COUNT=0)
