cmake_minimum_required(VERSION 3.21)
project(SynapSYS_Client
        VERSION 1.0.0
        LANGUAGES CXX
)

# Linux and Windows only.
if(APPLE)
    message(FATAL_ERROR "SynapSYS does not support macOS.")
endif()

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
# Release builds keep the client out of core files, which would hold its keys;
# ON keeps them, for a build that is to be debugged from its crashes.
option(SYNAPSYS_ALLOW_CORE_DUMPS "Let Release builds of the client write core dumps" OFF)
# Voice and streaming calls through the LiveKit C++ SDK (cmake/LiveKitSdk.cmake).
# Off with MinGW: the SDK's Windows release is built with MSVC, so calls on
# Windows take the MSVC build (the windows-msvc-release preset).
if(MINGW)
    set(_synapsys_voice_default OFF)
else()
    set(_synapsys_voice_default ON)
endif()
option(SYNAPSYS_VOICE "Build voice and streaming calls (LiveKit C++ SDK)" ${_synapsys_voice_default})

# ---------------------------------------------------------------------------
# Compiler warnings & hardening
#
# Warnings apply to every config. The hardening flags, and why each is there,
# are in cmake/Hardening.cmake; each one is checked against the toolchain, so
# GCC and Clang, glibc and musl, ELF and PE all get what they support.
# ---------------------------------------------------------------------------
if(MSVC)
    # Sources are UTF-8; standard C++ (and/or/not, two-phase lookup); no min/max macros from windows.h;
    # M_PI from <cmath>. Narrowing conversions are left unwarned, as GCC and Clang leave them here.
    add_compile_options(/W3 /utf-8 /permissive- /Zc:__cplusplus /bigobj /wd4244 /wd4267 /wd4305)
    add_compile_definitions(NOMINMAX _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()
include(Hardening)

# A library installed outside the system's own directories (a self-built
# libsodium or Qt under /opt, say) stays findable from the installed binary.
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH ON)

# The build tree gets the same RUNPATH as the install. Otherwise CMake pads the
# build tree's (usually empty) RUNPATH with one ':' per character of the
# install one, so it can be rewritten in place on install, and the dynamic
# loader reads every empty entry as the current directory: a binary started
# from a folder holding a planted libQt6Core.so.6 would load that one.
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)

if(ENABLE_LTO AND CMAKE_BUILD_TYPE STREQUAL "Release")
    include(CheckIPOSupported)
    check_ipo_supported(RESULT _ipo_supported OUTPUT _ipo_error)
    # GCC cannot inline fortify-headers' checked wrappers (Alpine's _FORTIFY_SOURCE) in a link-time optimized link.
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND EXISTS "${CMAKE_SYSROOT}/usr/include/fortify/stdio.h")
        set(_ipo_supported NO)
        set(_ipo_error "GCC with fortify-headers")
    endif()
    if(_ipo_supported)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
        # Such a link holds the whole program in memory: two at a time, however many jobs compile.
        set_property(GLOBAL APPEND PROPERTY JOB_POOLS lto_link=2)
        set(CMAKE_JOB_POOL_LINK lto_link)
    else()
        message(STATUS "LTO requested but not supported: ${_ipo_error}")
    endif()
endif()

# ---------------------------------------------------------------------------
# Dependencies
# ---------------------------------------------------------------------------
# 6.8 is the oldest Qt this is built and tested against.
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Network Widgets Svg Concurrent Multimedia MultimediaWidgets LinguistTools)

# The remembered login lives in the OS credential store: the Secret Service
# over D-Bus on Linux, DPAPI on Windows. Optional on Linux so a build without
# D-Bus still works; CredentialStore then keeps nothing, and "remember me" is
# not offered.
if(UNIX)
    find_package(Qt6 COMPONENTS DBus)
endif()
# 1.0.19 brought the HKDF the DM handshake and ratchet derive their keys with.
find_package(Sodium 1.0.19 REQUIRED)

# MicroTeX, vendored, draws the formulas in math blocks and inline math.
add_subdirectory(third_party/microtex)

# Nayuki's QR Code generator, vendored, draws the code of a contact link (17b).
add_subdirectory(third_party/qrcodegen)

qt_standard_project_setup()

# ---------------------------------------------------------------------------
# Sources
# ---------------------------------------------------------------------------
file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
# The call engine is a library of its own: LiveKit's, or a stand-in that says
# this build has no voice. Everything else reaches it through src/voice/VoiceEngine.h.
list(FILTER SOURCES EXCLUDE REGEX "/src/voice/(engine/|capture/x11/X11WindowGrabber\\.)")
if(SYNAPSYS_VOICE)
    include(LiveKitSdk)
    file(GLOB VOICE_ENGINE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/voice/engine/livekit/*.cpp"
                                                     "${CMAKE_CURRENT_SOURCE_DIR}/src/voice/engine/livekit/*.h")
else()
    file(GLOB VOICE_ENGINE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/voice/engine/stub/*.cpp")
endif()
list(APPEND VOICE_ENGINE_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/voice/engine/VoiceEngine.h"
                                 "${CMAKE_CURRENT_SOURCE_DIR}/src/voice/engine/VideoFrames.h"
                                 "${CMAKE_CURRENT_SOURCE_DIR}/src/voice/capture/x11/X11WindowGrabber.cpp"
                                 "${CMAKE_CURRENT_SOURCE_DIR}/src/voice/capture/x11/X11WindowGrabber.h")
add_library(synapsys_voice_engine STATIC ${VOICE_ENGINE_SOURCES})

# On X11, windows are listed from the window manager (src/voice/capture/x11/X11Windows.cpp: Qt's own list shows
# panels and desktops, and many windows without their titles) and read through Composite and shared
# memory (X11WindowGrabber: Qt's capture reads the screen, so a covered window shows what covers it).
if(UNIX)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(XCB QUIET IMPORTED_TARGET xcb xcb-composite xcb-shm)
    endif()
    if(XCB_FOUND)
        target_link_libraries(synapsys_voice_engine PUBLIC PkgConfig::XCB)
        target_compile_definitions(synapsys_voice_engine PUBLIC SYNAPSYS_HAVE_XCB=1)
    endif()
endif()

# A stream's own sound is read from PipeWire (src/voice/engine/livekit/SoundCapture.cpp), on Windows from a
# process loopback (SoundCaptureWasapi.cpp): one program's, or every program's but this app's.
if(SYNAPSYS_VOICE AND WIN32)
    target_link_libraries(synapsys_voice_engine PRIVATE mmdevapi ole32)
endif()
if(SYNAPSYS_VOICE AND UNIX AND PkgConfig_FOUND)
    pkg_check_modules(PIPEWIRE QUIET IMPORTED_TARGET libpipewire-0.3)
    if(PIPEWIRE_FOUND)
        target_link_libraries(synapsys_voice_engine PRIVATE PkgConfig::PIPEWIRE)
        target_compile_definitions(synapsys_voice_engine PUBLIC SYNAPSYS_HAVE_PIPEWIRE=1)
    endif()
endif()
set_target_properties(synapsys_voice_engine PROPERTIES AUTOMOC ON)
target_include_directories(synapsys_voice_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(synapsys_voice_engine PUBLIC Qt6::Core Qt6::Multimedia)
if(SYNAPSYS_VOICE)
    target_link_libraries(synapsys_voice_engine PRIVATE LiveKit::livekit Sodium::sodium)
    target_compile_definitions(synapsys_voice_engine PUBLIC SYNAPSYS_HAVE_VOICE=1)
    if(LIVEKIT_FFI_VAAPI)
        target_compile_definitions(synapsys_voice_engine PRIVATE SYNAPSYS_LIVEKIT_VAAPI=1)
    endif()
    if(LIVEKIT_FFI_NVENC)
        target_compile_definitions(synapsys_voice_engine PRIVATE SYNAPSYS_LIVEKIT_NVENC=1)
    endif()
endif()
file(GLOB_RECURSE HEADERS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")
list(FILTER HEADERS EXCLUDE REGEX "/src/voice/(engine/|capture/x11/X11WindowGrabber\\.)")
file(GLOB_RECURSE FORMS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.ui")
# Named, not globbed: a recursive glob from the source root also took in
# tests/math.qrc, embedding the math font twice, and would take in any .qrc
# a build directory inside the source tree ever holds.
set(RESOURCES ${CMAKE_CURRENT_SOURCE_DIR}/resources.qrc)

set(CMAKE_AUTOUIC_SEARCH_PATHS
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/pages/chat
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/pages/login
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/pages/settings/user
        ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/pages/settings/server
)

# Everything but the entry point, built once: the application and the tests link it.
list(FILTER SOURCES EXCLUDE REGEX "/src/app/main\\.cpp$")
add_library(synapsys_client_core STATIC ${SOURCES} ${HEADERS} ${FORMS})
target_include_directories(synapsys_client_core PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_BINARY_DIR}
        ${CMAKE_CURRENT_BINARY_DIR}/synapsys_client_core_autogen/include
)
target_compile_definitions(synapsys_client_core PUBLIC
        SYNAPSYS_VERSION="${PROJECT_VERSION}")
# Debug output stays in debug builds: in a release it would reach the user's
# journal, with names and server words in it. Warnings still go.
target_compile_definitions(synapsys_client_core PUBLIC
        $<$<CONFIG:Release,MinSizeRel,RelWithDebInfo>:QT_NO_DEBUG_OUTPUT>)
target_link_libraries(synapsys_client_core PUBLIC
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
        qrcodegen
        synapsys_voice_engine
)
if(TARGET Qt6::DBus)
    target_link_libraries(synapsys_client_core PUBLIC Qt6::DBus)
    target_compile_definitions(synapsys_client_core PUBLIC SYNAPSYS_HAVE_QTDBUS=1)
endif()
if(WIN32)
    target_link_libraries(synapsys_client_core PUBLIC crypt32 ws2_32 advapi32)
endif()

qt_add_executable(SynapSYS_Client
        ${CMAKE_CURRENT_SOURCE_DIR}/src/app/main.cpp
        ${RESOURCES}
)

# Suppresses the console window on Windows; the WIN32_EXECUTABLE target
# property is simply ignored on other platforms, so this is safe everywhere.
set_target_properties(SynapSYS_Client PROPERTIES WIN32_EXECUTABLE TRUE)
if(WIN32)
    # The user-facing name on Windows is SynapSYS; the CMake target keeps its name.
    set_target_properties(SynapSYS_Client PROPERTIES OUTPUT_NAME "SynapSYS")
endif()

if(SYNAPSYS_ALLOW_CORE_DUMPS)
    target_compile_definitions(SynapSYS_Client PRIVATE SYNAPSYS_ALLOW_CORE_DUMPS=1)
endif()

target_link_libraries(SynapSYS_Client PRIVATE synapsys_client_core)
if(SYNAPSYS_VOICE)
    livekit_deploy_runtime(SynapSYS_Client)
    livekit_install_runtime()
    if(UNIX)
        set_property(TARGET SynapSYS_Client APPEND PROPERTY INSTALL_RPATH "$ORIGIN/../lib/${PROJECT_NAME}")
    endif()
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
    target_compile_definitions(synapsys_client_core PRIVATE
            APP_TRANSLATIONS_RELDIR="${_translations_from_bin}"
            APP_TRANSLATIONS_DIR="${CMAKE_INSTALL_FULL_DATADIR}/${PROJECT_NAME}/translations"
    )
endif()

# ---------------------------------------------------------------------------
# Translations
# ---------------------------------------------------------------------------
set(TRANSLATIONS
        lang/client_en_US.ts
        lang/client_en_GB.ts
        lang/client_de_DE.ts
)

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

# The .qm files are made where a single-configuration generator (Ninja, Make) puts the
# executable; only a multi-configuration one (Visual Studio) puts it in a folder per
# configuration, where they are copied. No COMMENT: Ninja folds a POST_BUILD comment into the
# link step's one status line.
if(CMAKE_CONFIGURATION_TYPES)
    foreach(QM_FILE ${QM_FILES})
        add_custom_command(TARGET SynapSYS_Client POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different ${QM_FILE} $<TARGET_FILE_DIR:SynapSYS_Client>)
    endforeach()
endif()

# libsodium's runtime DLL isn't a Qt library, so windeployqt won't bundle
# it - copy it next to the exe explicitly (see FindSodium.cmake).
if(WIN32 AND Sodium_RUNTIME_LIBRARY)
    add_custom_command(TARGET SynapSYS_Client POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${Sodium_RUNTIME_LIBRARY}"
            $<TARGET_FILE_DIR:SynapSYS_Client>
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
    install(FILES packaging/linux/synapsys.desktop
            DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    # One icon per size the theme directory promises: menus, docks and
    # HiDPI each pick the size they draw at instead of scaling one down.
    foreach(size 32 48 64 128 256 512)
        install(FILES packaging/linux/icons/${size}/synapsys.png
                DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps)
    endforeach()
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
        ${CMAKE_SOURCE_DIR}/docs/ADDITIONAL_TERMS.md
        ${CMAKE_SOURCE_DIR}/docs/TRADEMARKS.md
        ${CMAKE_SOURCE_DIR}/docs/THIRD_PARTY_LICENSES.md
        ${CMAKE_SOURCE_DIR}/docs/PRIVACY.md
        ${CMAKE_SOURCE_DIR}/docs/SECURITY-USERS.md
        ${CMAKE_SOURCE_DIR}/SECURITY.md
)

if(WIN32)
    install(FILES ${SYNAPSYS_LICENSE_FILES} DESTINATION .)
    set(_synapsys_licenses licenses)
else()
    install(FILES ${SYNAPSYS_LICENSE_FILES}
            DESTINATION ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME})
    set(_synapsys_licenses ${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}/licenses)
endif()
install(DIRECTORY ${CMAKE_SOURCE_DIR}/LICENSES/ DESTINATION ${_synapsys_licenses})
if(SYNAPSYS_VOICE)
    livekit_install_notices(SynapSYS_Client ${_synapsys_licenses}/livekit-ffi)
endif()

# ---------------------------------------------------------------------------
# Windows DLL deployment (windeployqt)
#
# Only meaningful for a native Windows build (run inside your VM), or when
# `windeployqt` is reachable via Wine on Linux. Wire this up as its own
# build target rather than a POST_BUILD step so a plain `cmake --build`
# doesn't require windeployqt to be present.
#
# CPack packages only what install() stages, so the DLLs the two deploy
# targets put next to the built exe are installed from the build directory.
# Run the ntldd-deploy target before cpack.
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

        # Every deployed DLL, including the plugin subfolders (platforms,
        # multimedia, ...). Test executables and build internals are excluded.
        install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/"
                DESTINATION .
                FILES_MATCHING
                PATTERN "tst_*" EXCLUDE
                PATTERN "CMakeFiles" EXCLUDE
                PATTERN "_CPack_Packages" EXCLUDE
                PATTERN "tests" EXCLUDE
                PATTERN "third_party" EXCLUDE
                PATTERN "Testing" EXCLUDE
                PATTERN "*_autogen" EXCLUDE
                PATTERN "_deps" EXCLUDE
                PATTERN "livekit-ffi" EXCLUDE
                PATTERN "*.dll"
        )

        # MSVC's runtime (msvcp140.dll, vcruntime140*.dll) goes beside the exe, so no
        # redistributable has to be installed first.
        if(MSVC)
            set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
            include(InstallRequiredSystemLibraries)
        endif()

        # Fail loudly if the deploy targets were not run before cpack.
        install(CODE "
            if(NOT EXISTS \"${CMAKE_CURRENT_BINARY_DIR}/platforms/qwindows.dll\")
                message(FATAL_ERROR \"Deployment missing: build the windeployqt target (MSYS2: ntldd-deploy) before running cpack\")
            endif()
        ")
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