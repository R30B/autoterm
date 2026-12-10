cmake_minimum_required(VERSION 3.20)

# Workaround for older CMakeLists.txt in fetched dependencies
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "Minimum policy version for compatibility")
if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
endif()

project(autoterm VERSION 0.1.0 LANGUAGES C CXX)

# Require C++17
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Windows SDK version check (ConPTY requires 10.0.17763.0+)
if(WIN32)
    if(DEFINED CMAKE_SYSTEM_VERSION AND CMAKE_SYSTEM_VERSION VERSION_LESS "10.0.17763.0")
        message(FATAL_ERROR "Windows SDK 10.0.17763.0 or later required for ConPTY support")
    endif()
endif()

# Export compile_commands.json for editors
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Configure standard output directories (LLVM / OpenCV convention)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# ─── Dependencies via FetchContent ───────────────────────────────────────────

include(FetchContent)

# yaml-cpp for YAML script parsing
FetchContent_Declare(
    yaml-cpp
    GIT_REPOSITORY https://github.com/jbeder/yaml-cpp.git
    GIT_TAG 0.8.0
    GIT_SHALLOW TRUE
)
set(YAML_CPP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(YAML_CPP_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)

# CLI11 for command-line argument parsing
FetchContent_Declare(
    CLI11
    GIT_REPOSITORY https://github.com/CLIUtils/CLI11.git
    GIT_TAG v2.4.2
    GIT_SHALLOW TRUE
)

# GoogleTest for unit testing
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.15.2
    GIT_SHALLOW TRUE
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

# Lua 5.4 for embedded scripting
FetchContent_Declare(
    lua
    GIT_REPOSITORY https://github.com/lua/lua.git
    GIT_TAG v5.4.7
    GIT_SHALLOW TRUE
)
FetchContent_GetProperties(lua)
if(NOT lua_POPULATED)
    FetchContent_Populate(lua)
    file(GLOB lua_sources "${lua_SOURCE_DIR}/*.c")
    list(REMOVE_ITEM lua_sources "${lua_SOURCE_DIR}/lua.c" "${lua_SOURCE_DIR}/luac.c" "${lua_SOURCE_DIR}/onelua.c")
    add_library(lua_lib STATIC ${lua_sources})
    target_include_directories(lua_lib PUBLIC "${lua_SOURCE_DIR}")
    set_target_properties(lua_lib PROPERTIES
        C_STANDARD 99
        OUTPUT_NAME "lua"
    )
    if(MSVC)
        target_compile_definitions(lua_lib PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()
endif()

# neovim/libvterm for headless virtual terminal screen emulation
FetchContent_Declare(
    libvterm
    GIT_REPOSITORY https://github.com/neovim/libvterm.git
    GIT_TAG 934bc2fbf21800ac3458a499df8820ca5fb45fd3
)
FetchContent_GetProperties(libvterm)
if(NOT libvterm_POPULATED)
    FetchContent_Populate(libvterm)
    file(GLOB libvterm_sources "${libvterm_SOURCE_DIR}/src/*.c")
    add_library(vterm_lib STATIC ${libvterm_sources})
    target_include_directories(vterm_lib
        PUBLIC "${libvterm_SOURCE_DIR}/include"
        PRIVATE "${libvterm_SOURCE_DIR}/src"
    )
    set_target_properties(vterm_lib PROPERTIES
        C_STANDARD 99
        OUTPUT_NAME "vterm"
    )
    if(MSVC)
        target_compile_definitions(vterm_lib PRIVATE _CRT_SECURE_NO_WARNINGS)
    endif()
endif()

FetchContent_MakeAvailable(yaml-cpp CLI11 googletest)

# ─── Core Library: libautoterm ───────────────────────────────────────────────

add_library(autoterm_lib STATIC
    src/expect.cpp
    src/script.cpp
    src/ansi.cpp
    src/lua_engine.cpp
    src/ipc.cpp
    src/transcript.cpp
    src/session_manager.cpp
    src/daemon.cpp
)
add_library(libautoterm ALIAS autoterm_lib)
add_library(winexpect_lib ALIAS autoterm_lib)
add_library(libwinexpect ALIAS autoterm_lib)

target_include_directories(autoterm_lib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(autoterm_lib PUBLIC
    yaml-cpp::yaml-cpp
    lua_lib
    vterm_lib
)

# Platform-specific backend sources and libraries
if(WIN32)
    target_sources(autoterm_lib PRIVATE
        src/platform/windows/session.cpp
    )
    target_link_libraries(autoterm_lib PUBLIC kernel32)
else()
    target_sources(autoterm_lib PRIVATE
        src/platform/linux/session.cpp
    )
    find_library(UTIL_LIB util)
    if(UTIL_LIB)
        target_link_libraries(autoterm_lib PUBLIC ${UTIL_LIB})
    endif()
endif()

# ─── CLI Executable ─────────────────────────────────────────────────────────

add_subdirectory(cli)

# ─── Tests ───────────────────────────────────────────────────────────────────

enable_testing()
add_subdirectory(tests)
