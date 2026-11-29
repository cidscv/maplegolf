# The game's code, the libraries that stand in for the N64's, and the program.

# The game's code, warned about only where a 64-bit host would go wrong: a
# pointer cut to 32 bits, or a number taken for a pointer
add_library(mg64_game_options INTERFACE)
target_link_libraries(mg64_game_options INTERFACE mg64_headers)
target_compile_options(mg64_game_options INTERFACE
    -Wpointer-to-int-cast
    -Wint-to-pointer-cast
    -Wno-format
    # GCC 14 made these errors, but the game's C89 code relies on them
    -Wno-error=implicit-function-declaration
    -Wno-error=incompatible-pointer-types
    -Wno-error=int-conversion
    # Clang warns at what the matched code does on purpose: calls to
    # GetCourseRecordIndex, left unprototyped (see course.h); fabsf taken of
    # integers, which it converts as the game meant; and the notice's float
    # compared with the double M_PI (see DrawCourseResultsNotice)
    $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-deprecated-non-prototype>
    $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-absolute-value>
    $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-literal-range>
)
# The KMC C library's random numbers and trigonometry, and libultra's sine
# and cosine, in place of the host's, which differ from them and from each
# other (see port/kmc_names.h)
target_compile_options(mg64_game_options INTERFACE
    "SHELL:-include \"${CMAKE_CURRENT_SOURCE_DIR}/include/port/kmc_names.h\""
)
target_link_libraries(mg64_game_options INTERFACE mg64_kmc mg64_gu mg64_math)

set(main_sources ${MG64_GAME_SOURCES})
foreach(overlay IN LISTS MG64_OVERLAY_NAMES)
    list(REMOVE_ITEM main_sources ${MG64_OVERLAY_${overlay}_SOURCES})
endforeach()

include(ShiftJisSources)
mg64_encode_shift_jis(main_copies ${main_sources})
add_library(mg64_game_main OBJECT ${main_copies})
target_link_libraries(mg64_game_main PRIVATE mg64_game_options)
mg64_skip_pointer_pair_checks(mg64_game_main src/math/math_util.c src/game/game.c)

# Each overlay is a library of its own, so that the linker can gather its
# variables where osPcResetSegment finds them
set(overlay_targets "")
foreach(overlay IN LISTS MG64_OVERLAY_NAMES)
    mg64_encode_shift_jis(overlay_copies ${MG64_OVERLAY_${overlay}_SOURCES})
    add_library(mg64_${overlay} OBJECT ${overlay_copies})
    target_link_libraries(mg64_${overlay} PRIVATE mg64_game_options)
    list(APPEND overlay_targets mg64_${overlay})
endforeach()

add_subdirectory(os)
add_subdirectory(gu)
add_subdirectory(kmc)
add_subdirectory(nusys)
add_subdirectory(mus)
add_subdirectory(gfx)
add_subdirectory(game)
add_subdirectory(platform)
add_subdirectory(menu)
add_subdirectory(net)

if(ANDROID)
    # SDL's Java activity loads the program as libmain.so and calls its
    # SDL_main, which SDL_main.h makes of main. The game's own atan2f,
    # atanf and acosf are bound within the library: otherwise the C
    # library's, which Android loads before any app, would stand in for
    # them, and change the game's numbers.
    add_library(mariogolf64 SHARED platform/main.c)
    set_target_properties(mariogolf64 PROPERTIES OUTPUT_NAME main LINKER_LANGUAGE CXX)
    target_link_options(mariogolf64 PRIVATE "LINKER:-Bsymbolic")
elseif(WIN32)
    # A program for Windows' desktop, which opens no console window; started
    # from a console, SDL writes its log there. The resources give it its
    # icon and version.
    add_executable(mariogolf64 WIN32 platform/main.c platform/windows/mariogolf64.rc)
    set_source_files_properties(platform/windows/mariogolf64.rc PROPERTIES
        COMPILE_DEFINITIONS "MG64_VERSION_MAJOR=${PROJECT_VERSION_MAJOR};MG64_VERSION_MINOR=${PROJECT_VERSION_MINOR};MG64_VERSION_PATCH=${PROJECT_VERSION_PATCH}"
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/icon.ico"
    )
else()
    add_executable(mariogolf64 platform/main.c)
endif()
target_link_libraries(mariogolf64 PRIVATE
    mg64_headers
    mg64_game_main
    ${overlay_targets}
    mg64_game_support
    mg64_platform
    mg64_settings_menu
    mg64_netplay
    mg64_nusys
    mg64_mus
    mg64_audio_output
    mg64_gpu
    mg64_gfx
    mg64_ultra
    mg64_gu
    SDL3::SDL3
)
# The relay server that online games use for room codes, unless --relay
# names another: "name" or "name:port". Empty for none, when only --relay
# or playing straight between games works.
set(MG64_DEFAULT_RELAY "" CACHE STRING "The relay server's address that the program uses by default")
set_property(SOURCE platform/main.c APPEND PROPERTY
    COMPILE_DEFINITIONS "MG64_DEFAULT_RELAY=\"${MG64_DEFAULT_RELAY}\""
)

# The Windows build's zip, for players: the program, a readme, and
# shortcuts that host and join online games. The text files get Windows'
# line ends, which cmd needs of a batch file.
if(WIN32)
    set(package_dir "${CMAKE_CURRENT_BINARY_DIR}/package/mariogolf64")
    set(package_sources "${PROJECT_SOURCE_DIR}/port/package/windows")
    # With a relay, the shortcuts make and join rooms by code; without, the
    # host forwards a port, and the others type its address
    if(MG64_DEFAULT_RELAY STREQUAL "")
        set(MG64_PACKAGE_USES_RELAY 0)
        file(READ "${PROJECT_SOURCE_DIR}/port/package/windows/online-direct.txt" MG64_PACKAGE_ONLINE_STEPS)
    else()
        set(MG64_PACKAGE_USES_RELAY 1)
        file(READ "${PROJECT_SOURCE_DIR}/port/package/windows/online-relay.txt" MG64_PACKAGE_ONLINE_STEPS)
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${PROJECT_SOURCE_DIR}/port/package/windows/online-direct.txt"
        "${PROJECT_SOURCE_DIR}/port/package/windows/online-relay.txt"
    )
    foreach(file IN ITEMS "README.txt" "Host an online game.bat" "Join an online game.bat")
        configure_file("${package_sources}/${file}" "${package_dir}/${file}" @ONLY NEWLINE_STYLE CRLF)
    endforeach()
    add_custom_target(mg64_windows_zip
        COMMAND "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:mariogolf64>" "${package_dir}/"
        # The debug information is most of the program's size, and players
        # have no debugger; the symbols stay, for Wine's and Windows' reports
        COMMAND "${CMAKE_STRIP}" --strip-debug "${package_dir}/$<TARGET_FILE_NAME:mariogolf64>"
        COMMAND "${CMAKE_COMMAND}" -E tar cf "${CMAKE_BINARY_DIR}/mariogolf64-windows.zip" --format=zip mariogolf64
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/package"
        DEPENDS mariogolf64
        BYPRODUCTS "${CMAKE_BINARY_DIR}/mariogolf64-windows.zip"
        COMMENT "Packing the Windows zip"
        VERBATIM
    )
endif()
include(OverlaySections)
mg64_gather_overlay_variables(TARGET mariogolf64 OVERLAYS ${MG64_OVERLAY_NAMES})
