cmake_minimum_required(VERSION 3.21)
project(SynapSYS_Client
        VERSION 0.9.1
        LANGUAGES CXX
)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
# ---------------------------------------------------------------------------
# Build type
# ---------------------------------------------------------------------------
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Release" "RelWithDebInfo")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

option(ENABLE_LTO "Enable interprocedural/link-time optimization in Release builds" ON)
option(ENABLE_PACKAGING "Include CPack packaging rules" ON)

# ---------------------------------------------------------------------------
# Compiler warnings & hardening
#
# Warnings apply to every config. The hardening flags (stack protector,
# fortify, RELRO/BIND_NOW) are only meaningful in optimized builds and only
# on GNU-like toolchains targeting ELF; RELRO/BIND_NOW are linker features
# that don't exist for PE (Windows) targets, so they're skipped there.
# ---------------------------------------------------------------------------
add_compile_options(-Wall -Wextra -Wpedantic)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    # Position-independent everywhere, so ASLR applies to the executable
    # itself and not only to the libraries it loads.
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    add_compile_options(-Wformat -Werror=format-security)
    add_compile_options($<$<CONFIG:Release,RelWithDebInfo>:-fstack-protector-strong>)
    add_compile_options($<$<CONFIG:Release,RelWithDebInfo>:-fstack-clash-protection>)
    add_compile_definitions($<$<CONFIG:Release,RelWithDebInfo>:_FORTIFY_SOURCE=2>)
    add_compile_definitions($<$<CONFIG:Release,RelWithDebInfo>:_GLIBCXX_ASSERTIONS>)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|i[3-6]86")
        add_compile_options($<$<CONFIG:Release,RelWithDebInfo>:-fcf-protection=full>)
    endif()

    if(WIN32)
        # The PE equivalents: ASLR (with the full 64-bit range), DEP.
        add_link_options($<$<CONFIG:Release,RelWithDebInfo>:-Wl,--dynamicbase,--nxcompat,--high-entropy-va>)
    else()
        add_link_options($<$<CONFIG:Release,RelWithDebInfo>:-Wl,-z,relro,-z,now,-z,noexecstack>)
        add_link_options($<$<CONFIG:Release,RelWithDebInfo>:-pie>)
    endif()
endif()

if(ENABLE_LTO AND CMAKE_BUILD_TYPE STREQUAL "Release")
    include(CheckIPOSupported)
    check_ipo_supported(RESULT _ipo_supported OUTPUT _ipo_error)
    if(_ipo_supported)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
    else()
        message(STATUS "LTO requested but not supported: ${_ipo_error}")
    endif()
endif()

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Widgets Svg Concurrent Multimedia MultimediaWidgets LinguistTools)

# The remembered login lives in the OS credential store: the Secret Service
# over D-Bus on Linux, DPAPI on Windows. Optional on Linux so a build without
# D-Bus still works; CredentialStore then falls back to the settings file.
if(UNIX AND NOT APPLE)
    find_package(Qt6 COMPONENTS DBus)
endif()
find_package(Sodium REQUIRED)

# MicroTeX, vendored, draws the formulas in math blocks and inline math.
add_subdirectory(third_party/microtex)

qt_standard_project_setup()

# ---------------------------------------------------------------------------
# Sources
# ---------------------------------------------------------------------------
file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
file(GLOB_RECURSE HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")
file(GLOB_RECURSE FORMS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.ui")
file(GLOB_RECURSE RESOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*.qrc")

set(CMAKE_AUTOUIC_SEARCH_PATHS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/components
)

qt_add_executable(SynapSYS_Client
        ${SOURCES}
        ${HEADERS}
        ${FORMS}
        ${RESOURCES}
)

# Suppresses the console window on Windows; the WIN32_EXECUTABLE target
# property is simply ignored on other platforms, so this is safe everywhere.
set_target_properties(SynapSYS_Client PROPERTIES WIN32_EXECUTABLE TRUE)

target_include_directories(SynapSYS_Client PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/components
        ${CMAKE_CURRENT_BINARY_DIR}
)

target_compile_definitions(SynapSYS_Client PRIVATE
        SYNAPSYS_VERSION="${PROJECT_VERSION}")

target_link_libraries(SynapSYS_Client PRIVATE
        Qt6::Core
        Qt6::Gui
        Qt6::Network
        Qt6::Widgets
        Qt6::Svg
        Qt6::Concurrent
        Qt6::Multimedia
        Qt6::MultimediaWidgets
        Sodium::sodium
        microtex
)

if(TARGET Qt6::DBus)
    target_link_libraries(SynapSYS_Client PRIVATE Qt6::DBus)
    target_compile_definitions(SynapSYS_Client PRIVATE SYNAPSYS_HAVE_QTDBUS=1)
endif()
if(WIN32)
    target_link_libraries(SynapSYS_Client PRIVATE crypt32)
endif()

include(GNUInstallDirs)

# Tells the binary where the installed translations are, since per Linux
# packaging convention they don't live next to the executable (see the
# install() rules below). Two forms: relative to the executable, which
# holds wherever the tree ends up (a .deb under /usr, a .tar.gz unpacked
# anywhere, a custom prefix), and the absolute path of this configure as
# a fallback. No-op on Windows, where translations sit beside the .exe.
if(NOT WIN32)
    file(RELATIVE_PATH _translations_from_bin
            "${CMAKE_INSTALL_FULL_BINDIR}"
            "${CMAKE_INSTALL_FULL_DATADIR}/${PROJECT_NAME}/translations")
    target_compile_definitions(SynapSYS_Client PRIVATE
            APP_TRANSLATIONS_RELDIR="${_translations_from_bin}"
            APP_TRANSLATIONS_DIR="${CMAKE_INSTALL_FULL_DATADIR}/${PROJECT_NAME}/translations"
    )
endif()

# ---------------------------------------------------------------------------
# Translations
# ---------------------------------------------------------------------------
set(TRANSLATIONS lang/client_en_US.ts lang/client_de_DE.ts)

# Qt6::lrelease is an imported executable target provided by the
# LinguistTools component - resolves correctly for both native and
# cross (mingw) Qt kits, unlike guessing a path with find_program().
set(QM_FILES "")
foreach(TS_FILE ${TRANSLATIONS})
    get_filename_component(TS_NAME ${TS_FILE} NAME_WE)
    set(QM_FILE "${CMAKE_CURRENT_BINARY_DIR}/${TS_NAME}.qm")
    list(APPEND QM_FILES ${QM_FILE})

    add_custom_command(
            OUTPUT ${QM_FILE}
            COMMAND Qt6::lrelease ${CMAKE_SOURCE_DIR}/${TS_FILE} -qm ${QM_FILE}
            DEPENDS ${CMAKE_SOURCE_DIR}/${TS_FILE}
            COMMENT "Compiling translation ${TS_FILE}"
    )
endforeach()

add_custom_target(Translations ALL DEPENDS ${QM_FILES})
add_dependencies(SynapSYS_Client Translations)

foreach(QM_FILE ${QM_FILES})
    add_custom_command(TARGET SynapSYS_Client POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy ${QM_FILE} $<TARGET_FILE_DIR:SynapSYS_Client>
            COMMENT "Copying ${QM_FILE} to output directory"
    )
endforeach()

# libsodium's runtime DLL isn't a Qt library, so windeployqt won't bundle
# it - copy it next to the exe explicitly (see FindSodium.cmake).
if(WIN32 AND Sodium_RUNTIME_LIBRARY)
    add_custom_command(TARGET SynapSYS_Client POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${Sodium_RUNTIME_LIBRARY}"
            $<TARGET_FILE_DIR:SynapSYS_Client>
            COMMENT "Copying libsodium runtime DLL"
    )
endif()

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------
if(WIN32)
    install(TARGETS SynapSYS_Client RUNTIME DESTINATION .)
    install(FILES ${QM_FILES} DESTINATION .)
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/assets/ DESTINATION assets)
    if(Sodium_RUNTIME_LIBRARY)
        install(FILES "${Sodium_RUNTIME_LIBRARY}" DESTINATION .)
    endif()
else()
    install(TARGETS SynapSYS_Client RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    install(FILES ${QM_FILES} DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}/translations)
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/assets/ DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}/assets)
    if(EXISTS ${CMAKE_SOURCE_DIR}/packaging/linux/synapsys.desktop)
        install(FILES packaging/linux/synapsys.desktop
                DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
        install(FILES assets/icon.png
                DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps
                RENAME synapsys.png)
    endif()
endif()

# ---------------------------------------------------------------------------
# Licensing
#
# LGPLv3 4(b) requires the GPL and LGPL texts to accompany the binary, and the
# OFL requires the same for IBM Plex. AGPL-3.0 6 requires our own licence text
# to accompany it. The packaged tarball/installer is the conveyed work, so
# these are not optional.
#
# ADDITIONAL_TERMS.md and TRADEMARKS.md ship alongside because both are
# referenced from LICENSE's companion documents and from the --licenses output;
# a licence that points at a file the package does not contain is no better
# than no licence at all.
# ---------------------------------------------------------------------------
set(SYNAPSYS_LICENSE_FILES
        ${CMAKE_SOURCE_DIR}/LICENSE
        ${CMAKE_SOURCE_DIR}/ADDITIONAL_TERMS.md
        ${CMAKE_SOURCE_DIR}/TRADEMARKS.md
        ${CMAKE_SOURCE_DIR}/THIRD_PARTY_LICENSES.md
)

if(WIN32)
    install(FILES ${SYNAPSYS_LICENSE_FILES} DESTINATION .)
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/LICENSES/ DESTINATION licenses)
else()
    install(FILES ${SYNAPSYS_LICENSE_FILES}
            DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME})
    install(DIRECTORY ${CMAKE_SOURCE_DIR}/LICENSES/
            DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}/licenses)
endif()

# ---------------------------------------------------------------------------
# Windows DLL deployment (windeployqt)
#
# Only meaningful for a native Windows build (run inside your VM), or when
# `windeployqt` is reachable via Wine on Linux. Wire this up as its own
# build target rather than a POST_BUILD step so a plain `cmake --build`
# doesn't require windeployqt to be present.
# ---------------------------------------------------------------------------
if(WIN32)
    find_program(WINDEPLOYQT_EXECUTABLE
            NAMES windeployqt windeployqt6
            HINTS "${Qt6_DIR}/../../../bin"
    )
    if(WINDEPLOYQT_EXECUTABLE)
        add_custom_target(windeployqt
                COMMAND ${WINDEPLOYQT_EXECUTABLE}
                --release
                --no-translations
                $<TARGET_FILE:SynapSYS_Client>
                DEPENDS SynapSYS_Client
                COMMENT "Running windeployqt to bundle Qt runtime DLLs"
        )

        # windeployqt only resolves Qt's own DLLs/plugins - on MSYS2 it
        # misses transitive non-Qt deps (harfbuzz, pcre2, zstd, libsodium's
        # own runtime chain, etc.). ntldd fills that gap.
        if(DEFINED ENV{MSYSTEM})
            find_program(NTLDD_EXECUTABLE NAMES ntldd)
            find_program(BASH_EXECUTABLE NAMES bash)
            if(NTLDD_EXECUTABLE AND BASH_EXECUTABLE)
                add_custom_target(ntldd-deploy
                        COMMAND ${BASH_EXECUTABLE} "${CMAKE_SOURCE_DIR}/cmake/collect-runtime-deps.sh"
                        $<TARGET_FILE:SynapSYS_Client>
                        $<TARGET_FILE_DIR:SynapSYS_Client>
                        DEPENDS windeployqt
                        COMMENT "Copying transitive runtime DLLs via ntldd"
                )
            else()
                message(STATUS
                        "ntldd not found - install with: pacman -S \${MINGW_PACKAGE_PREFIX}-ntldd. "
                        "Needed to catch transitive DLLs windeployqt misses on MSYS2.")
            endif()
        endif()
    else()
        message(STATUS "windeployqt not found - 'windeployqt' target unavailable. "
                "Run it manually from the Qt kit's bin/ dir after building.")
    endif()
endif()

# ---------------------------------------------------------------------------
# Packaging (CPack)
# ---------------------------------------------------------------------------
if(ENABLE_PACKAGING)
    include(Packaging)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
option(SYNAPSYS_BUILD_TESTS "Build the unit test suite" ON)

if(SYNAPSYS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()