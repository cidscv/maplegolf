# Writes the port's version.c: the project's version, the git revision that
# the program was built from, with "-dirty" when the tree had changes, or
# "unknown" outside a git checkout, and a hash of the code that the program
# builds from, which online play compares: two builds of the same code play
# the same game, whatever their commits, and a change to the README alone
# changes nothing. It runs at each build, as the
# revision changes without CMake knowing, and rewrites the file only when
# the text changes, so that an unchanged revision rebuilds nothing.
#
# Run as a script: cmake -DVERSION=<x.y.z> -DSOURCE_DIR=<repository>
#     -DOUTPUT=<version.c> -P WriteVersion.cmake

cmake_minimum_required(VERSION 3.30)

if(NOT DEFINED VERSION OR NOT DEFINED SOURCE_DIR OR NOT DEFINED OUTPUT)
    message(FATAL_ERROR "WriteVersion.cmake needs VERSION, SOURCE_DIR and OUTPUT")
endif()

set(revision "unknown")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" describe --always --dirty --abbrev=8 --exclude=*
        WORKING_DIRECTORY "${SOURCE_DIR}"
        OUTPUT_VARIABLE described
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE result
        ERROR_QUIET
    )
    if(result EQUAL 0 AND NOT described STREQUAL "")
        set(revision "${described}")
    endif()
endif()

# The code: the game's, the libraries', the port's, the build's, and the
# lists that place the ROM's files, as the working tree has them. Through
# git, its files, but for those it ignores; else, every file under them.
set(code_paths
    src include lib port/src port/include port/cmake
    CMakeLists.txt CMakePresets.json port/CMakeLists.txt
    layout.txt assets.txt textures.txt undefined_syms.txt
)
set(code_files "")
if(GIT_FOUND)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" ls-files --cached --others --exclude-standard -- ${code_paths}
        WORKING_DIRECTORY "${SOURCE_DIR}"
        OUTPUT_VARIABLE listed
        RESULT_VARIABLE result
        ERROR_QUIET
    )
    if(result EQUAL 0)
        string(REPLACE "\n" ";" code_files "${listed}")
    endif()
endif()
if(code_files STREQUAL "")
    foreach(path IN LISTS code_paths)
        if(IS_DIRECTORY "${SOURCE_DIR}/${path}")
            file(GLOB_RECURSE found RELATIVE "${SOURCE_DIR}" "${SOURCE_DIR}/${path}/*")
            list(APPEND code_files ${found})
        else()
            list(APPEND code_files "${path}")
        endif()
    endforeach()
endif()
list(FILTER code_files EXCLUDE REGEX "(^$|__pycache__|\\.pyc$)")
list(REMOVE_DUPLICATES code_files)
list(SORT code_files)
set(hashes "")
foreach(path IN LISTS code_files)
    # A file deleted but still in git's index has nothing to hash
    if(EXISTS "${SOURCE_DIR}/${path}" AND NOT IS_DIRECTORY "${SOURCE_DIR}/${path}")
        file(SHA256 "${SOURCE_DIR}/${path}" hash)
        string(APPEND hashes "${path} ${hash}\n")
    endif()
endforeach()
string(SHA256 code_hash "${hashes}")
string(SUBSTRING "${code_hash}" 0 16 code_hash)

set(text "// Written by WriteVersion.cmake at each build\n\n#include \"version.h\"\n\nconst char g_PortVersion[] = \"${VERSION}\";\nconst char g_PortRevision[] = \"${revision}\";\nconst char g_PortCodeHash[] = \"${code_hash}\";\n")
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" old)
endif()
if(NOT old STREQUAL text)
    file(WRITE "${OUTPUT}" "${text}")
endif()
