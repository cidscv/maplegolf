# The relay server, which carries online games' messages between players.
# It's built with the port, and also alone, as a project of its own, on a
# server that needs only CMake and a C compiler (see README.md):
#
#     cmake -S port/relay -B build/relay -DCMAKE_BUILD_TYPE=Release
#     cmake --build build/relay

cmake_minimum_required(VERSION 3.20...3.30)

if(NOT DEFINED PROJECT_NAME)
    project(mariogolf64_relay LANGUAGES C)
    set(CMAKE_C_STANDARD 11)
    set(CMAKE_C_STANDARD_REQUIRED ON)
    list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/../cmake")
    include(Enet)
    add_library(mg64_relay_protocol STATIC "${CMAKE_CURRENT_LIST_DIR}/../src/net/relay_protocol.c")
    target_include_directories(mg64_relay_protocol PUBLIC "${CMAKE_CURRENT_LIST_DIR}/../src/net")
    set(relay_warnings -Wall -Wextra)
else()
    set(relay_warnings "")
endif()

add_executable(mariogolf64-relay relay_server.c)
target_link_libraries(mariogolf64-relay PRIVATE mg64_relay_protocol mg64_enet)
if(relay_warnings)
    target_compile_options(mariogolf64-relay PRIVATE ${relay_warnings})
else()
    target_link_libraries(mariogolf64-relay PRIVATE mg64_port_warnings)
endif()

# A program that needs no library on the server, not even the C library's,
# to download and run on any Linux; the Release workflow builds it so, with
# musl's C library, whose static linking is whole
option(MG64_RELAY_STATIC "Link the relay server statically" OFF)
if(MG64_RELAY_STATIC)
    target_link_options(mariogolf64-relay PRIVATE -static)
endif()
