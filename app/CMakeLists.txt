cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(w800_zephyr_demo)

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../VERSION" APP_VERSION_RAW)
string(STRIP "${APP_VERSION_RAW}" APP_VERSION)
target_compile_definitions(app PRIVATE APP_VERSION="${APP_VERSION}")
target_sources(app PRIVATE src/main.c)
