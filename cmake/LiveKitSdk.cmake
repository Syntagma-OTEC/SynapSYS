# Locates the prebuilt LiveKit C++ SDK, downloading the official release
# archive when LIVEKIT_SDK_DIR is not given. Nothing here builds WebRTC.
#
# Provides:
#   LiveKit::livekit            imported target
#   livekit_deploy_runtime(tgt...) copies the SDK's shared libraries next to tgt
#   livekit_install_runtime()   installs them alongside the app

set(LIVEKIT_SDK_VERSION "1.12.2" CACHE STRING "LiveKit C++ SDK release to download")
set(LIVEKIT_SDK_DIR "" CACHE PATH "Unpacked LiveKit C++ SDK release (empty = download)")
# Release flavour to download, e.g. "ubuntu-22.04-x64" for an AppImage that
# must run on older glibc. Empty = pick from the host.
set(LIVEKIT_SDK_PLATFORM "" CACHE STRING "LiveKit SDK release flavour (empty = host)")

if(NOT LIVEKIT_SDK_DIR)
    set(_lk_hash "")
    if(WIN32)
        set(_lk_platform "windows-x64")
        set(_lk_ext "zip")
        if(LIVEKIT_SDK_VERSION STREQUAL "1.12.2")
            set(_lk_hash "196f1e86b306c427baed71eeea8c1ea1f8f40a10f087e646447719e3c647bdbb")
        endif()
    elseif(APPLE)
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
            set(_lk_platform "macos-arm64")
            if(LIVEKIT_SDK_VERSION STREQUAL "1.12.2")
                set(_lk_hash "e3ae4a320dae037bf62eafa01148ef30a26c781e9c0cf1920cbbbbc9ce8545b5")
            endif()
        else()
            set(_lk_platform "macos-x64")
            if(LIVEKIT_SDK_VERSION STREQUAL "1.12.2")
                set(_lk_hash "0b8ff2d2f1af59136f8076fb6707c094cacc8fbc0a78bcbefd56959f35499955")
            endif()
        endif()
        set(_lk_ext "tar.gz")
    else()
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
            set(_lk_platform "linux-arm64")
            if(LIVEKIT_SDK_VERSION STREQUAL "1.12.2")
                set(_lk_hash "16b4492d13964e6b54788af9879c9c56b3b2ea60319766d1eee18f732599b140")
            endif()
        else()
            set(_lk_platform "linux-x64")
            if(LIVEKIT_SDK_VERSION STREQUAL "1.12.2")
                set(_lk_hash "a8fee121eba4acba1032ed2ff41d18adbba4e9c707962f48712eaa82f0cc0785")
            endif()
        endif()
        set(_lk_ext "tar.gz")
    endif()

    if(LIVEKIT_SDK_PLATFORM)
        set(_lk_platform "${LIVEKIT_SDK_PLATFORM}")
        set(_lk_hash "")
        if(_lk_platform MATCHES "^windows")
            set(_lk_ext "zip")
        else()
            set(_lk_ext "tar.gz")
        endif()
        if(LIVEKIT_SDK_VERSION STREQUAL "1.12.2" AND _lk_platform STREQUAL "ubuntu-22.04-x64")
            set(_lk_hash "a262e98006f95bd24f75c44068eeeaeb91d4830c75f6c20fee032c8fefd1b034")
        endif()
    endif()

    set(_lk_url "https://github.com/livekit/client-sdk-cpp/releases/download/v${LIVEKIT_SDK_VERSION}/livekit-sdk-${_lk_platform}-${LIVEKIT_SDK_VERSION}.${_lk_ext}")
    message(STATUS "LiveKit SDK: ${_lk_url}")

    include(FetchContent)
    if(_lk_hash)
        FetchContent_Declare(livekit_sdk URL "${_lk_url}" URL_HASH "SHA256=${_lk_hash}"
                             DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    else()
        FetchContent_Declare(livekit_sdk URL "${_lk_url}" DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    endif()
    FetchContent_MakeAvailable(livekit_sdk)
    set(LIVEKIT_SDK_DIR "${livekit_sdk_SOURCE_DIR}" CACHE PATH "" FORCE)
endif()

find_package(LiveKit 1.12 CONFIG REQUIRED
    PATHS "${LIVEKIT_SDK_DIR}/lib/cmake/LiveKit"
    NO_DEFAULT_PATH)

# The SDK ships Release binaries only. On MSVC a Debug app would mix debug and
# release STL layouts across the SDK boundary, so every config uses Release.
set_target_properties(LiveKit::livekit PROPERTIES
    MAP_IMPORTED_CONFIG_DEBUG Release
    MAP_IMPORTED_CONFIG_RELWITHDEBINFO Release
    MAP_IMPORTED_CONFIG_MINSIZEREL Release)

if(WIN32)
    file(GLOB LIVEKIT_RUNTIME_LIBS "${LIVEKIT_SDK_DIR}/bin/*.dll")
else()
    file(GLOB LIVEKIT_RUNTIME_LIBS "${LIVEKIT_SDK_DIR}/lib/*.so*" "${LIVEKIT_SDK_DIR}/lib/*.dylib")
endif()

# One copy per build folder, which every target built there depends on: a
# POST_BUILD copy per target would have several write the same file at once.
# The targets find the copies through the $ORIGIN entry of their RUNPATH, and
# liblivekit.so finds liblivekit_ffi.so through its own.
function(livekit_deploy_runtime)
    file(RELATIVE_PATH _here "${CMAKE_BINARY_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
    string(MAKE_C_IDENTIFIER "livekit_runtime_${_here}" _copier)
    if(NOT TARGET ${_copier})
        set(_copies "")
        foreach(_lib IN LISTS LIVEKIT_RUNTIME_LIBS)
            get_filename_component(_name "${_lib}" NAME)
            add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${_name}"
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_lib}" "${CMAKE_CURRENT_BINARY_DIR}/${_name}"
                DEPENDS "${_lib}"
                VERBATIM)
            list(APPEND _copies "${CMAKE_CURRENT_BINARY_DIR}/${_name}")
        endforeach()
        add_custom_target(${_copier} DEPENDS ${_copies})
    endif()
    foreach(_target IN LISTS ARGN)
        add_dependencies(${_target} ${_copier})
    endforeach()
endfunction()

function(livekit_install_runtime)
    if(WIN32)
        install(FILES ${LIVEKIT_RUNTIME_LIBS} DESTINATION bin)
    else()
        install(FILES ${LIVEKIT_RUNTIME_LIBS} DESTINATION lib)
    endif()
endfunction()
