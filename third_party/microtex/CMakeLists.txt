# MicroTeX, vendored: the core library and its Qt backend, as one static
# library. See README.SynapSYS.md for where it comes from and what changed.

# Third-party code is not held to the client's own warning flags, but it is
# held to the hardening ones: this parses formulas that come from other
# people's messages. Only the warning options are taken out of what the top
# level set; -w below silences the rest.
get_property(_microtex_options DIRECTORY PROPERTY COMPILE_OPTIONS)
list(REMOVE_ITEM _microtex_options -Wall -Wextra -Wpedantic)
set_property(DIRECTORY PROPERTY COMPILE_OPTIONS "${_microtex_options}")
set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

file(GLOB_RECURSE MICROTEX_SOURCES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/lib/*.cpp")

add_library(microtex STATIC
        ${MICROTEX_SOURCES}
        platform/qt/graphic_qt.cpp)

# The configuration header the upstream build generates.
set(PROJECT_VERSION_MAJOR 1)
set(PROJECT_VERSION_MINOR 0)
set(PROJECT_VERSION_PATCH 0)
configure_file(lib/microtexconfig.h.in "${CMAKE_CURRENT_BINARY_DIR}/microtexconfig.h" @ONLY)

target_include_directories(microtex PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/lib"
        "${CMAKE_CURRENT_SOURCE_DIR}/platform/qt"
        "${CMAKE_CURRENT_BINARY_DIR}")

# Glyphs are drawn from the outlines in the .clm2 data, so no font file is
# ever loaded; no logging, no debug drawing, no searching disks for fonts.
# Public: the headers read GLYPH_RENDER_TYPE too, and every user of them has to
# see the same configuration as the library.
target_compile_definitions(microtex PUBLIC MICROTEX_STATIC GLYPH_RENDER_TYPE=1)

target_compile_features(microtex PUBLIC cxx_std_17)
set_target_properties(microtex PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    target_compile_options(microtex PRIVATE /utf-8 /w)
    target_compile_definitions(microtex PUBLIC _HAS_STD_BYTE=1)
else()
    target_compile_options(microtex PRIVATE -w -fexceptions)
endif()

target_link_libraries(microtex PUBLIC Qt6::Gui)
