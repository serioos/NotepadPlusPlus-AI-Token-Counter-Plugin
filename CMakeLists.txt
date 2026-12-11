cmake_minimum_required(VERSION 3.20)
project(TokenCount VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TOKENCOUNT_USE_PCRE2 "Use PCRE2 for exact tiktoken Unicode regex pre-tokenization" ON)
option(TOKENCOUNT_BUILD_TESTS "Build tokenizer unit tests and CLI verifier" ON)

# Generate single-source-of-truth version header and Windows resource file
set(TOKENCOUNT_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/version.h.in"
    "${TOKENCOUNT_GENERATED_DIR}/version.h"
    @ONLY
)
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/version.rc.in"
    "${TOKENCOUNT_GENERATED_DIR}/version.rc"
    @ONLY
)

# Statically link MSVC runtime so the Notepad++ plugin DLL has zero VC++ redistributable dependencies
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

# Fetch and build PCRE2 statically with Unicode property and JIT support
if(TOKENCOUNT_USE_PCRE2)
    include(FetchContent)
    set(_saved_build_shared_libs "${BUILD_SHARED_LIBS}")
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(PCRE2_BUILD_PCRE2_8 ON CACHE BOOL "" FORCE)
    set(PCRE2_BUILD_PCRE2_16 OFF CACHE BOOL "" FORCE)
    set(PCRE2_BUILD_PCRE2_32 OFF CACHE BOOL "" FORCE)
    set(PCRE2_BUILD_PCRE2GREP OFF CACHE BOOL "" FORCE)
    set(PCRE2_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(PCRE2_SUPPORT_UNICODE ON CACHE BOOL "" FORCE)
    set(PCRE2_SUPPORT_JIT ON CACHE BOOL "" FORCE)
    set(PCRE2_STATIC_RUNTIME ON CACHE BOOL "" FORCE)

    FetchContent_Declare(
        pcre2
        GIT_REPOSITORY https://github.com/PCRE2Project/pcre2.git
        GIT_TAG pcre2-10.44
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(pcre2)
    set(BUILD_SHARED_LIBS "${_saved_build_shared_libs}" CACHE BOOL "" FORCE)
endif()

function(tokencount_apply_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4 /utf-8)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# Core cross-platform BPE tokenizer static library
add_library(tokencount_core STATIC
    src/BpeTokenizer.h
    src/BpeTokenizer.cpp
)

target_include_directories(tokencount_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(TOKENCOUNT_USE_PCRE2)
    target_compile_definitions(tokencount_core PUBLIC
        TOKENCOUNT_USE_PCRE2=1
        PCRE2_STATIC=1
    )
    if(TARGET pcre2-8-static)
        target_link_libraries(tokencount_core PUBLIC pcre2-8-static)
    else()
        target_link_libraries(tokencount_core PUBLIC pcre2-8)
    endif()
endif()

tokencount_apply_warnings(tokencount_core)

# Notepad++ Plugin DLL (Windows only)
if(WIN32)
    add_library(TokenCount SHARED
        src/PluginMain.cpp
        src/PluginController.h
        src/PluginController.cpp
        src/TokenPanel.h
        src/TokenPanel.cpp
        src/StringFormat.h
        "${TOKENCOUNT_GENERATED_DIR}/version.rc"
    )

    target_include_directories(TokenCount PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${TOKENCOUNT_GENERATED_DIR}
    )

    target_compile_definitions(TokenCount PRIVATE
        UNICODE
        _UNICODE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
    )

    target_link_libraries(TokenCount PRIVATE
        tokencount_core
        user32
        gdi32
    )

    set_target_properties(TokenCount PROPERTIES
        PREFIX ""
        OUTPUT_NAME "TokenCount"
    )

    tokencount_apply_warnings(TokenCount)
endif()

# Unit tests and CLI verification tool
if(TOKENCOUNT_BUILD_TESTS)
    enable_testing()

    add_executable(test_bpe tests/test_bpe.cpp)
    target_link_libraries(test_bpe PRIVATE tokencount_core)
    tokencount_apply_warnings(test_bpe)
    add_test(NAME test_bpe COMMAND test_bpe)

    add_executable(tokencount_cli tests/tokencount_cli.cpp)
    target_link_libraries(tokencount_cli PRIVATE tokencount_core)
    tokencount_apply_warnings(tokencount_cli)
endif()
