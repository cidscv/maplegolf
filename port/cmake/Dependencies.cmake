# Finds what the port builds against: SDL 3 for the window, input, audio and
# GPU, the C library's maths functions, and the Python that runs the build's
# scripts.
#
# SDL is downloaded and built as part of the project, linked statically, so
# that every build has the same SDL and needs nothing installed to run. The
# download is SDL's release archive, checked against its hash, which a tag
# in SDL's repository couldn't guarantee: a tag can move. The archive also
# holds the android-project that the Android app is packed from.
# Distributions' SDL can also lack libusb, through which alone SDL reaches
# the Wii U GameCube controller adapter (Ubuntu's does). MG64_USE_SYSTEM_SDL
# builds against an installed SDL instead.

include(FetchContent)

# 3.4 is the first with SDL_SavePNG, which writes --screenshot's image
set(MG64_SDL_MINIMUM_VERSION 3.4.0)

option(MG64_USE_SYSTEM_SDL "Build against an installed SDL 3 instead of building one" OFF)

if(MG64_USE_SYSTEM_SDL)
    find_package(SDL3 ${MG64_SDL_MINIMUM_VERSION} REQUIRED CONFIG)
else()
    FetchContent_Declare(SDL3
        URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz
        URL_HASH SHA256=f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f
    )
    set(SDL_SHARED OFF CACHE BOOL "")
    set(SDL_STATIC ON CACHE BOOL "")
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "")
    # SDL uses libusb where its headers are found, and loads the library when
    # it starts, so the program still runs without it, minus the adapter
    set(SDL_HIDAPI_LIBUSB ON CACHE BOOL "")
    FetchContent_MakeAvailable(SDL3)
endif()

if(NOT TARGET SDL3::SDL3)
    message(FATAL_ERROR "SDL3 provided no SDL3::SDL3 target")
endif()

# Dear ImGui draws the settings menu over the game, through its SDL 3 and
# SDL_GPU backends. Its releases are tags, so the download is the archive
# that GitHub makes of the tag, checked against its hash.
FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.93.1.tar.gz
    URL_HASH SHA256=ab054563b427b32d3096a1bd975813d355aaabecfeb537f13cfda9d1dedfe2af
)
FetchContent_MakeAvailable(imgui)
add_library(mg64_imgui STATIC
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp"
    "${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp"
)
target_include_directories(mg64_imgui SYSTEM PUBLIC "${imgui_SOURCE_DIR}" "${imgui_SOURCE_DIR}/backends")
target_compile_definitions(mg64_imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_link_libraries(mg64_imgui PUBLIC SDL3::SDL3)

# The C library's maths functions, which Unix C libraries keep apart in
# libm. Windows' C runtime holds them itself; MinGW's libm is an empty
# stand-in.
add_library(mg64_math INTERFACE IMPORTED)
if(NOT WIN32)
    set_target_properties(mg64_math PROPERTIES IMPORTED_LIBNAME m)
endif()

find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)

# ENet carries online play's messages over UDP, in order and resent when
# lost. Its releases are tags, so the download is the archive that GitHub
# makes of the tag, checked against its hash. Its own CMakeLists asks for
# an old CMake, so the port builds its sources itself, telling it what the
# host's sockets have, as its configure checks would; SOURCE_SUBDIR names a
# folder that the archive lacks, so that only the download happens.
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
