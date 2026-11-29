include_guard(GLOBAL)
include(FetchContent)

# ENet carries online play's messages over UDP, in order and resent when
# lost, for the game and for the relay server, which port/relay also builds
# alone, so that a server needs only CMake and a C compiler. Its releases
# are tags, so the download is the archive that GitHub makes of the tag,
# checked against its hash. Its own CMakeLists asks for an old CMake, so
# this builds its sources itself, telling it what the host's sockets have,
# as its configure checks would; SOURCE_SUBDIR names a folder that the
# archive lacks, so that only the download happens.
FetchContent_Declare(enet
    URL https://github.com/lsalzman/enet/archive/refs/tags/v1.3.18.tar.gz
    URL_HASH SHA256=28603c895f9ed24a846478180ee72c7376b39b4bb1287b73877e5eae7d96b0dd
    SOURCE_SUBDIR mg64-sources-only
)
FetchContent_MakeAvailable(enet)
add_library(mg64_enet STATIC
    "${enet_SOURCE_DIR}/callbacks.c"
    "${enet_SOURCE_DIR}/compress.c"
    "${enet_SOURCE_DIR}/host.c"
    "${enet_SOURCE_DIR}/list.c"
    "${enet_SOURCE_DIR}/packet.c"
    "${enet_SOURCE_DIR}/peer.c"
    "${enet_SOURCE_DIR}/protocol.c"
    "${enet_SOURCE_DIR}/unix.c"
    "${enet_SOURCE_DIR}/win32.c"
)
target_include_directories(mg64_enet SYSTEM PUBLIC "${enet_SOURCE_DIR}/include")
if(WIN32)
    target_link_libraries(mg64_enet PUBLIC ws2_32 winmm)
else()
    target_compile_definitions(mg64_enet PRIVATE
        HAS_FCNTL=1
        HAS_POLL=1
        HAS_GETADDRINFO=1
        HAS_GETNAMEINFO=1
        HAS_INET_PTON=1
        HAS_INET_NTOP=1
        HAS_MSGHDR_FLAGS=1
        HAS_SOCKLEN_T=1
    )
endif()
